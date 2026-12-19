/*
 * Lightweight PS4 replacement for Aleph One's SndfileDecoder.
 * Supports OGG Vorbis (via PacBrew libvorbisfile) and PCM/float WAV.
 */

#include "SndfileDecoder.h"
#include "FileHandler.h"

#include <cstring>
#include <vorbis/vorbisfile.h>

struct Ps4DecoderState {
	enum Kind { None, Ogg, Wav } kind = None;
	OggVorbis_File vf{};
	bool vf_open = false;
	uint32_t wav_data_offset = 0;
	uint32_t wav_data_size = 0;
	uint32_t wav_pos_bytes = 0;
	uint16_t wav_audio_format = 0;
	uint16_t wav_bits_per_sample = 0;
};

static size_t rw_ogg_read(void* ptr, size_t size, size_t nmemb, void* datasource) {
	return SDL_RWread(static_cast<SDL_RWops*>(datasource), ptr, size, nmemb);
}

static int rw_ogg_seek(void* datasource, ogg_int64_t offset, int whence) {
	int sdl_whence = RW_SEEK_SET;
	if (whence == SEEK_CUR) sdl_whence = RW_SEEK_CUR;
	else if (whence == SEEK_END) sdl_whence = RW_SEEK_END;
	Sint64 r = SDL_RWseek(static_cast<SDL_RWops*>(datasource), offset, sdl_whence);
	return (r < 0) ? -1 : 0;
}

static long rw_ogg_tell(void* datasource) {
	return static_cast<long>(SDL_RWtell(static_cast<SDL_RWops*>(datasource)));
}

static uint16_t read_le16(const uint8_t* p) {
	return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t read_le32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) |
	       (static_cast<uint32_t>(p[1]) << 8) |
	       (static_cast<uint32_t>(p[2]) << 16) |
	       (static_cast<uint32_t>(p[3]) << 24);
}

static bool try_open_wav(SDL_RWops* rw, Ps4DecoderState* st, SF_INFO* info) {
	SDL_RWseek(rw, 0, RW_SEEK_SET);
	uint8_t header[12];
	if (SDL_RWread(rw, header, 1, 12) != 12) return false;
	if (std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0) {
		return false;
	}

	bool have_fmt = false;
	bool have_data = false;
	uint16_t channels = 0;
	uint32_t samplerate = 0;
	uint16_t audio_format = 0;
	uint16_t bits = 0;
	uint32_t data_offset = 0;
	uint32_t data_size = 0;

	while (true) {
		uint8_t chunk[8];
		if (SDL_RWread(rw, chunk, 1, 8) != 8) break;
		uint32_t csize = read_le32(chunk + 4);
		if (std::memcmp(chunk, "fmt ", 4) == 0 && csize >= 16) {
			uint8_t fmt[16];
			if (SDL_RWread(rw, fmt, 1, 16) != 16) return false;
			audio_format = read_le16(fmt + 0);
			channels = read_le16(fmt + 2);
			samplerate = read_le32(fmt + 4);
			bits = read_le16(fmt + 14);
			if (csize > 16) SDL_RWseek(rw, csize - 16, RW_SEEK_CUR);
			have_fmt = true;
		} else if (std::memcmp(chunk, "data", 4) == 0) {
			data_offset = static_cast<uint32_t>(SDL_RWtell(rw));
			data_size = csize;
			have_data = true;
			break;
		} else {
			SDL_RWseek(rw, csize, RW_SEEK_CUR);
		}
		if (csize & 1) SDL_RWseek(rw, 1, RW_SEEK_CUR);
	}

	if (!have_fmt || !have_data || (channels != 1 && channels != 2) || samplerate == 0) {
		return false;
	}
	if (!((audio_format == 1 && (bits == 8 || bits == 16)) || (audio_format == 3 && bits == 32))) {
		return false;
	}

	uint32_t bytes_per_sample = bits / 8;
	uint32_t frame_bytes = bytes_per_sample * channels;
	st->kind = Ps4DecoderState::Wav;
	st->wav_data_offset = data_offset;
	st->wav_data_size = data_size;
	st->wav_pos_bytes = 0;
	st->wav_audio_format = audio_format;
	st->wav_bits_per_sample = bits;

	info->channels = channels;
	info->samplerate = static_cast<int>(samplerate);
	info->frames = static_cast<int64_t>(data_size / frame_bytes);
	info->seekable = 1;
	info->sections = 1;
	info->format = 0;

	SDL_RWseek(rw, data_offset, RW_SEEK_SET);
	return true;
}

SndfileDecoder::SndfileDecoder() : sndfile(nullptr), rwops(nullptr) {
	std::memset(&sfinfo, 0, sizeof(sfinfo));
}

SndfileDecoder::~SndfileDecoder() {
	Close();
}

bool SndfileDecoder::Open(FileSpecifier& File) {
	Close();
	std::unique_ptr<OpenedFile> of(new OpenedFile());
	if (!File.Open(*of)) return false;

	rwops = of->TakeRWops();
	if (!rwops) return false;

	auto* st = new Ps4DecoderState();

	if (try_open_wav(rwops, st, &sfinfo)) {
		sndfile = reinterpret_cast<SNDFILE*>(st);
		return true;
	}

	SDL_RWseek(rwops, 0, RW_SEEK_SET);
	ov_callbacks cb{};
	cb.read_func = rw_ogg_read;
	cb.seek_func = rw_ogg_seek;
	cb.close_func = nullptr;
	cb.tell_func = rw_ogg_tell;

	if (ov_open_callbacks(rwops, &st->vf, nullptr, 0, cb) == 0) {
		vorbis_info* vi = ov_info(&st->vf, -1);
		if (vi && (vi->channels == 1 || vi->channels == 2) && vi->rate > 0) {
			st->kind = Ps4DecoderState::Ogg;
			st->vf_open = true;
			sfinfo.channels = vi->channels;
			sfinfo.samplerate = static_cast<int>(vi->rate);
			sfinfo.frames = static_cast<int64_t>(ov_pcm_total(&st->vf, -1));
			sfinfo.seekable = ov_seekable(&st->vf) ? 1 : 0;
			sfinfo.sections = 1;
			sfinfo.format = 0;
			sndfile = reinterpret_cast<SNDFILE*>(st);
			return true;
		}
		ov_clear(&st->vf);
	}

	delete st;
	SDL_RWclose(rwops);
	rwops = nullptr;
	return false;
}

int32 SndfileDecoder::Decode(uint8* buffer, int32 max_length) {
	if (!sndfile || !rwops || max_length <= 0) return 0;
	auto* st = reinterpret_cast<Ps4DecoderState*>(sndfile);

	if (st->kind == Ps4DecoderState::Ogg) {
		int total_frames = max_length / BytesPerFrame();
		float* out = reinterpret_cast<float*>(buffer);
		int frames_written = 0;
		int bitstream = 0;
		while (frames_written < total_frames) {
			float** pcm = nullptr;
			long got = ov_read_float(&st->vf, &pcm, total_frames - frames_written, &bitstream);
			if (got <= 0) break;
			if (sfinfo.channels == 1) {
				std::memcpy(out + frames_written, pcm[0], static_cast<size_t>(got) * sizeof(float));
			} else {
				for (long i = 0; i < got; ++i) {
					out[(frames_written + i) * 2 + 0] = pcm[0][i];
					out[(frames_written + i) * 2 + 1] = pcm[1][i];
				}
			}
			frames_written += static_cast<int>(got);
		}
		return frames_written * BytesPerFrame();
	}

	if (st->kind == Ps4DecoderState::Wav) {
		int total_frames = max_length / BytesPerFrame();
		int src_bytes_per_sample = st->wav_bits_per_sample / 8;
		int src_frame_bytes = src_bytes_per_sample * sfinfo.channels;
		uint32_t remaining = (st->wav_pos_bytes < st->wav_data_size)
		                         ? (st->wav_data_size - st->wav_pos_bytes)
		                         : 0;
		int max_src_frames = static_cast<int>(remaining / static_cast<uint32_t>(src_frame_bytes));
		if (total_frames > max_src_frames) total_frames = max_src_frames;
		if (total_frames <= 0) return 0;

		float* out = reinterpret_cast<float*>(buffer);
		int total_samples = total_frames * sfinfo.channels;

		if (st->wav_audio_format == 3 && st->wav_bits_per_sample == 32) {
			size_t bytes = static_cast<size_t>(total_samples) * 4;
			size_t got = SDL_RWread(rwops, out, 1, bytes);
			st->wav_pos_bytes += static_cast<uint32_t>(got);
			return static_cast<int32>(got);
		}

		if (st->wav_audio_format == 1 && st->wav_bits_per_sample == 16) {
			int frames_done = 0;
			int16_t tmp[512];
			while (frames_done < total_frames) {
				int chunk_samples = (total_frames - frames_done) * sfinfo.channels;
				if (chunk_samples > 512) chunk_samples = 512;
				chunk_samples -= (chunk_samples % sfinfo.channels);
				size_t got = SDL_RWread(rwops, tmp, 2, static_cast<size_t>(chunk_samples));
				if (got == 0) break;
				st->wav_pos_bytes += static_cast<uint32_t>(got * 2);
				for (size_t i = 0; i < got; ++i) {
					out[frames_done * sfinfo.channels + static_cast<int>(i)] =
					    static_cast<float>(tmp[i]) / 32768.0f;
				}
				frames_done += static_cast<int>(got) / sfinfo.channels;
			}
			return frames_done * BytesPerFrame();
		}

		if (st->wav_audio_format == 1 && st->wav_bits_per_sample == 8) {
			int frames_done = 0;
			uint8_t tmp[512];
			while (frames_done < total_frames) {
				int chunk_samples = (total_frames - frames_done) * sfinfo.channels;
				if (chunk_samples > 512) chunk_samples = 512;
				chunk_samples -= (chunk_samples % sfinfo.channels);
				size_t got = SDL_RWread(rwops, tmp, 1, static_cast<size_t>(chunk_samples));
				if (got == 0) break;
				st->wav_pos_bytes += static_cast<uint32_t>(got);
				for (size_t i = 0; i < got; ++i) {
					out[frames_done * sfinfo.channels + static_cast<int>(i)] =
					    (static_cast<float>(tmp[i]) - 128.0f) / 128.0f;
				}
				frames_done += static_cast<int>(got) / sfinfo.channels;
			}
			return frames_done * BytesPerFrame();
		}
	}

	return 0;
}

void SndfileDecoder::Rewind() {
	Position(0);
}

void SndfileDecoder::Close() {
	if (sndfile) {
		auto* st = reinterpret_cast<Ps4DecoderState*>(sndfile);
		if (st->vf_open) {
			ov_clear(&st->vf);
			st->vf_open = false;
		}
		delete st;
		sndfile = nullptr;
	}
	if (rwops) {
		SDL_RWclose(rwops);
		rwops = nullptr;
	}
	std::memset(&sfinfo, 0, sizeof(sfinfo));
}

uint32_t SndfileDecoder::Position() {
	if (!sndfile) return 0;
	auto* st = reinterpret_cast<Ps4DecoderState*>(sndfile);
	if (st->kind == Ps4DecoderState::Ogg) {
		ogg_int64_t pos = ov_pcm_tell(&st->vf);
		return (pos > 0) ? static_cast<uint32_t>(pos) : 0;
	}
	if (st->kind == Ps4DecoderState::Wav) {
		uint32_t frame_bytes = static_cast<uint32_t>((st->wav_bits_per_sample / 8) * sfinfo.channels);
		return (frame_bytes > 0) ? (st->wav_pos_bytes / frame_bytes) : 0;
	}
	return 0;
}

void SndfileDecoder::Position(uint32_t position) {
	if (!sndfile || !rwops) return;
	auto* st = reinterpret_cast<Ps4DecoderState*>(sndfile);
	if (st->kind == Ps4DecoderState::Ogg) {
		ov_pcm_seek(&st->vf, static_cast<ogg_int64_t>(position));
	} else if (st->kind == Ps4DecoderState::Wav) {
		uint32_t frame_bytes = static_cast<uint32_t>((st->wav_bits_per_sample / 8) * sfinfo.channels);
		uint32_t target = position * frame_bytes;
		if (target > st->wav_data_size) target = st->wav_data_size;
		st->wav_pos_bytes = target;
		SDL_RWseek(rwops, st->wav_data_offset + target, RW_SEEK_SET);
	}
}
