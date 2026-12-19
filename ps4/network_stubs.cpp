/*
 * Offline/single-player network stubs and OpenOrbis runtime shims for Aleph One PS4
 * (built with DISABLE_NETWORKING).
 */

#include "cseries.h"
#include "player.h"
#include "network.h"
#include "network_dialogs.h"
#include "network_games.h"
#include "StarGameProtocol.h"
#include "InfoTree.h"
#include "metaserver_messages.h"
#include "network_dialog_widgets_sdl.h"

#include <cstring>
#include <string>

// OpenOrbis libc does not provide __cxa_thread_atexit_impl.
extern "C" int __cxa_thread_atexit_impl(void (*)(void*), void*, void*) {
	return 0;
}

int32 team_netgame_parameters[8][2] = {};

void NetUpdateUnconfirmedActionFlags() {}
int NetGetUnconfirmedActionFlagsCount() { return 0; }
uint32 NetGetUnconfirmedActionFlag(int) { return 0; }

bool NetAllowCarnageMessages() { return true; }
bool NetAllowSavingLevel() { return true; }
bool NetAllowOverlayMap() { return true; }

int NetGetLatency() { return 0; }
const NetworkStats& NetGetStats(int) {
	static NetworkStats s{};
	return s;
}
std::string NetSessionIdentifier() { return std::string(); }

void match_starts_with_existing_players(player_start_data*, short*) {}

short get_network_compass_state(short) { return 0; }
long get_player_net_ranking(short player_index, short* kills, short* deaths, bool) {
	if (kills) *kills = 0;
	if (deaths) *deaths = 0;
	return player_index;
}

void calculate_player_rankings(player_ranking_data* rankings) {
	if (rankings) std::memset(rankings, 0, sizeof(player_ranking_data));
}

void calculate_ranking_text(char* buffer, long ranking) {
	if (buffer) std::snprintf(buffer, 32, "%ld", ranking);
}

int hub_get_minimum_send_period() { return 1; }
void hub_set_minimum_send_period(int) {}

InfoTree StarPreferencesTree() {
	return InfoTree();
}

void StarGameProtocol::ParsePreferencesTree(InfoTree, std::string) {}

std::string GameListMessage::GameListEntry::game_string() const {
	return std::string();
}

void w_players_in_game2::update_display(bool) {}
