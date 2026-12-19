#ifndef ALEPHONE_PS4_SNDFILE_H
#define ALEPHONE_PS4_SNDFILE_H

#include <stdint.h>

typedef struct SNDFILE_tag SNDFILE;

typedef struct SF_INFO {
	int64_t frames;
	int samplerate;
	int channels;
	int format;
	int sections;
	int seekable;
} SF_INFO;

#endif /* ALEPHONE_PS4_SNDFILE_H */
