/*
 * Team play with three or four teams: who opposes whom, turn and response order, battle tokens,
 * elimination and the shared Extra Monster Zones. With two teams every function here gives the
 * same answers as the "1 - player" of the original two-player rules.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>
#include "card.h"
#include "duel.h"
#include "effect.h"
#include "field.h"
#include "group.h"
#include "interpreter.h"

#define TEAMS_STRING(x) #x
#define TEAMS_NUMBER(x) TEAMS_STRING(x)
static constexpr char teams_script[] =
#include "teams_script.inc"
;

// ---- Who is who

bool field::set_team_count(uint8_t count) {
	if(count == team_count)
		return true;
	if(count < 3 || count > MAX_TEAMS || is_multi() || pduel->cards.size() > 1)
		return false;
	team_count = count;
	infos.turn_player = team_id(0);
	return pduel->lua->open_teams(teams_script, static_cast<int>(sizeof(teams_script) - 1));
}

field::team_list field::teams_from(uint8_t team) const {
	team_list list;
	const uint32_t first = is_team(team) ? team_index(team) : 0;
	for(uint32_t i = 0; i < team_count; ++i) {
		const auto id = team_id((first + i) % team_count);
		if(!core.team_out[id])
			list.push(id);
	}
	return list;
}
field::team_list field::teams_out() const {
	team_list list;
	for(uint32_t i = 0; i < team_count; ++i) {
		if(is_out(team_id(i)))
			list.push(team_id(i));
	}
	return list;
}
field::team_list field::opposing(uint8_t team, bool everyone) const {
	team_list list;
	const uint8_t only = !everyone && is_multi() && core.focus_player == team ? core.focus_teams : 0;
	for(const uint8_t other : teams_from(team)) {
		if(other != team && (!only || (only >> team_index(other)) & 1))
			list.push(other);
	}
	return list;
}
uint8_t field::opponent(uint8_t team) const {
	if(!is_multi())
		return static_cast<uint8_t>(1 - team);
	if(!is_team(team))
		return PLAYER_NONE;
	const auto list = opposing(team);
	return list.count ? list.ids[0] : team;
}
uint8_t field::next_team(uint8_t team) const {
	if(!is_multi())
		return static_cast<uint8_t>(1 - team);
	const auto list = opposing(team, true);
	return list.count ? list.ids[0] : team;
}
uint8_t field::prev_team(uint8_t team) const {
	if(!is_multi())
		return static_cast<uint8_t>(1 - team);
	const auto list = opposing(team, true);
	return list.count ? list.ids[list.count - 1] : team;
}
uint8_t field::responder_after(uint8_t team) const {
	return prev_team(team);
}
uint8_t field::nth_side(uint8_t first, uint8_t n) const {
	if(!is_multi())
		return static_cast<uint8_t>(n ? 1 - first : first);
	if(!is_team(first))
		return PLAYER_NONE;
	// In response order: the first team, then backwards through the turn order
	const auto list = teams_from(first);
	if(!list.count)
		return first;
	n %= list.count;
	return list.ids[n ? list.count - n : 0];
}
void field::clear_priorities() {
	std::fill(std::begin(infos.priorities), std::end(infos.priorities), uint8_t{ 0 });
}
bool field::all_passed() const {
	const auto list = teams();
	return std::all_of(list.begin(), list.end(), [this](uint8_t team) { return infos.priorities[team] != 0; });
}

// ---- Players named by card scripts. "1 - tp" gives an opposing set: every team opposing tp.

static constexpr uint8_t set_owner(uint8_t set) {
	return static_cast<uint8_t>(1 - set);
}
bool field::to_team(uint8_t& id) const {
	if(!is_multi())
		return id <= 1;
	if(is_team(id))
		return true;
	if(id == 0) {
		id = team_id(0);
		return true;
	}
	if(id == 1)
		id = OPPOSING_LAST;
	if(is_opposing_set(id) && is_team(set_owner(id))) {
		id = opponent(set_owner(id));
		return true;
	}
	return false;
}
bool field::same_team(uint8_t arg, uint8_t team) const {
	if(!is_multi() || is_team(arg))
		return arg == team;
	if(arg == 0)
		return team == team_id(0);
	if(arg == 1)
		arg = OPPOSING_LAST;
	if(is_opposing_set(arg))
		return is_team(team) && team != set_owner(arg);
	return arg == team;
}
std::vector<field::side> field::side_list(uint8_t self, uint32_t location1, uint32_t location2) const {
	std::vector<side> sides;
	if(!is_multi()) {
		if(self <= 1) {
			sides.push_back({ self, location1 });
			sides.push_back({ static_cast<uint8_t>(1 - self), location2 });
		}
		return sides;
	}
	if(self == 0)
		self = team_id(0);
	else if(self == 1)
		self = OPPOSING_LAST;
	// "Everything on the field" reaches every team, even for an effect answering one of them
	const bool everyone = location1 == location2;
	// The Graveyard and the banished cards of an eliminated team are there for every other team
	auto add_out = [&](uint8_t from, uint32_t location) {
		location &= LOCATION_GRAVE | LOCATION_REMOVED;
		if(!location || (!everyone && core.focus_player == from && core.focus_teams && core.focus_event))
			return;
		for(const uint8_t team : teams_out()) {
			if(team != from)
				sides.push_back({ team, location });
		}
	};
	if(is_team(self)) {
		sides.push_back({ self, location1 });
		for(const uint8_t team : opposing(self, everyone))
			sides.push_back({ team, location2 });
		add_out(self, location2);
	} else if(is_opposing_set(self) && is_team(set_owner(self))) {
		for(const uint8_t team : opposing(set_owner(self), everyone))
			sides.push_back({ team, location1 });
		add_out(set_owner(self), location1);
		sides.push_back({ set_owner(self), location2 });
	}
	return sides;
}
// An effect that answers something an opposing team did only affects that team. Any other effect being
// activated or resolved (`resolving`) only affects the teams that met its condition when it was activated.
void field::set_focus(uint8_t playerid, const effect* peffect, const tevent& e, bool resolving) {
	core.focus_player = PLAYER_NONE;
	core.focus_teams = 0;
	core.focus_event = false;
	if(!is_multi() || !is_team(playerid) || (peffect->type & EFFECT_TYPE_CONTINUOUS))
		return;
	const auto code = e.event_code;
	if(!(code == 0 || code == EVENT_FREE_CHAIN || code == EVENT_ADJUST || (code & 0xfffff000u) == EVENT_PHASE || (code & 0xfffff000u) == EVENT_PHASE_START)) {
		for(const uint8_t team : { e.reason_player, e.event_player }) {
			if(is_team(team) && team != playerid && !core.team_out[team]) {
				core.focus_player = playerid;
				core.focus_teams = static_cast<uint8_t>(1u << team_index(team));
				core.focus_event = true;
				break;
			}
		}
	}
	if(resolving && !core.current_chain.empty()) {
		const auto& ch = core.current_chain.back();
		if(ch.opponents && ch.triggering_effect == peffect && ch.triggering_player == playerid) {
			core.focus_player = playerid;
			core.focus_teams = ch.opponents;
		}
	}
}
// Whose field a monster given to "your opponent" goes to
uint8_t field::receiving_team(uint8_t playerid) {
	if(!is_multi())
		return static_cast<uint8_t>(1 - playerid);
	const auto list = opposing(playerid);
	if(list.has(core.last_tributed_team))
		return core.last_tributed_team;
	for(const uint8_t team : list) {
		if(get_useable_count(nullptr, team, LOCATION_MZONE, playerid, LOCATION_REASON::TOFIELD) > 0)
			return team;
	}
	return opponent(playerid);
}

// ---- Prompts and messages for every team

void field::hint_event(uint64_t desc) {
	for(const uint8_t team : teams()) {
		auto message = pduel->new_message(MSG_HINT);
		message->write<uint8_t>(HINT_EVENT);
		message->write<uint8_t>(team);
		message->write<uint64_t>(desc);
	}
}
void field::hint_event_opposing(uint64_t desc) {
	for(const uint8_t team : opposing(infos.turn_player, true)) {
		auto message = pduel->new_message(MSG_HINT);
		message->write<uint8_t>(HINT_EVENT);
		message->write<uint8_t>(team);
		message->write<uint64_t>(desc);
	}
}
void field::reset_shuffle_checks() {
	std::fill(std::begin(core.shuffle_deck_check), std::end(core.shuffle_deck_check), false);
	std::fill(std::begin(core.shuffle_hand_check), std::end(core.shuffle_hand_check), false);
}
void field::shuffle_checked() {
	for(const uint8_t team : teams()) {
		if(core.shuffle_hand_check[team])
			shuffle(team, LOCATION_HAND);
	}
	for(const uint8_t team : teams()) {
		if(core.shuffle_deck_check[team])
			shuffle(team, LOCATION_DECK);
	}
}
void field::return_control(bool to_owner) {
	if(!is_multi()) {
		get_control(core.control_adjust_set[1 - infos.turn_player], nullptr, PLAYER_NONE, infos.turn_player, 0, 0, 0xff);
		get_control(core.control_adjust_set[infos.turn_player], nullptr, PLAYER_NONE, static_cast<uint8_t>(1 - infos.turn_player), 0, 0, 0xff);
		return;
	}
	for(const uint8_t team : teams_from(infos.turn_player)) {
		card_set returning;
		for(auto& set : core.control_adjust_set) {
			for(auto& pcard : set) {
				if((to_owner ? pcard->owner : pcard->refresh_control_status().first) == team)
					returning.insert(pcard);
			}
		}
		if(!returning.empty())
			get_control(std::move(returning), nullptr, PLAYER_NONE, team, 0, 0, 0xff);
	}
}

// ---- Zones. Extra Monster Zone 5 of a team is zone 6 of the next team in turn order.

uint8_t field::emz_neighbour(uint8_t team, uint32_t sequence) const {
	if(!is_multi())
		return static_cast<uint8_t>(1 - team);
	return team_id((team_index(team) + (sequence == 5 ? 1 : team_count - 1)) % team_count);
}
bool field::shares_extra_zone(const card* a, const card* b) const {
	if(a->current.location == LOCATION_MZONE && a->current.sequence >= 5)
		return emz_neighbour(a->current.controler, a->current.sequence) == b->current.controler;
	return b->current.location == LOCATION_MZONE && b->current.sequence >= 5
		&& emz_neighbour(a->current.controler, 11 - b->current.sequence) == b->current.controler;
}
// The team on the other side of one of the upper bits of a card's zone mask
static uint8_t team_across(const field* game_field, const card* pcard, uint32_t zone) {
	const auto team = pcard->current.controler;
	const auto sequence = pcard->current.sequence;
	if(pcard->current.location == LOCATION_MZONE && sequence >= 5)
		return game_field->emz_neighbour(team, sequence);
	if(zone == 5 || zone == 6)
		return game_field->emz_neighbour(team, 11 - zone);
	return game_field->emz_neighbour(team, sequence == 3 ? 6 : 5);
}
void field::get_cards_across(card_set* cset, uint32_t zones, const card* pcard, bool /*column*/) const {
	for(uint32_t zone = 0; zone < 16; ++zone) {
		if(!(zones & (1u << zone)))
			continue;
		const auto& side = player[team_across(this, pcard, zone)];
		const auto& list = zone < 8 ? side.list_mzone : side.list_szone;
		const auto sequence = zone % 8;
		if(sequence < list.size() && list[sequence])
			cset->insert(list[sequence]);
	}
}
bool field::is_zone_across_useable(const card* pcard, uint32_t zone) {
	return is_location_useable(team_across(this, pcard, zone), zone < 8 ? LOCATION_MZONE : LOCATION_SZONE, zone % 8) != FALSE;
}
uint32_t field::zone_shift(uint8_t from, uint8_t team) const {
	if(!is_multi())
		return from == team ? 0 : 16;
	return 16u * ((team_index(team) + team_count - team_index(from)) % team_count);
}
uint64_t field::disabled_zones() const {
	uint64_t zones = 0;
	for(uint32_t i = 0; i < team_count; ++i)
		zones |= static_cast<uint64_t>(player[team_id(i)].disabled_location & 0xffff) << (16 * i);
	return zones;
}
void field::disable_zones(effect* peffect, uint64_t zones) {
	if(!is_multi()) {
		player[0].disabled_location |= zones & 0xff7f;
		player[1].disabled_location |= (zones >> 16) & 0xff7f;
		return;
	}
	if(peffect->zone_value)
		zones = peffect->zone_value;
	const auto handler_player = peffect->get_handler_player();
	const uint32_t first = is_team(handler_player) ? team_index(handler_player) : 0;
	for(uint32_t i = 0; i < team_count; ++i)
		player[team_id((first + i) % team_count)].disabled_location |= (zones >> (16 * i)) & 0xff7f;
}
void field::link_shared_zones() {
	auto linked = [](uint32_t zones) { return (((zones >> 5) & 1) << 6) | (((zones >> 6) & 1) << 5); };
	if(!is_multi()) {
		player[0].disabled_location |= linked(player[1].disabled_location);
		player[1].disabled_location |= linked(player[0].disabled_location);
		return;
	}
	for(uint32_t i = 0; i < team_count; ++i) {
		auto& own = player[team_id(i)].disabled_location;
		auto& next = player[emz_neighbour(team_id(i), 5)].disabled_location;
		if((own & (1u << 5)) || (next & (1u << 6))) {
			own |= 1u << 5;
			next |= 1u << 6;
		}
	}
}
void field::disabled_zones_message() {
	auto message = pduel->new_message(MSG_FIELD_DISABLED);
	const auto zones = disabled_zones();
	if(!is_multi()) {
		message->write<uint32_t>(static_cast<uint32_t>(zones));
		return;
	}
	message->write<uint8_t>(team_count);
	for(uint32_t i = 0; i < team_count; ++i)
		message->write<uint16_t>(static_cast<uint16_t>(zones >> (16 * i)));
}

// ---- Attacks and battle tokens

uint8_t field::attacked_side() const {
	if(is_multi()) {
		if(core.attack_target && is_team(core.attack_target->current.controler) && core.attack_target->current.controler != infos.turn_player)
			return core.attack_target->current.controler;
		if(is_team(core.attacked_team))
			return core.attacked_team;
	}
	return next_team(infos.turn_player);
}
// A team can only be attacked once it has had a turn
bool field::can_be_attacked(uint8_t team) const {
	return !is_multi() || (!core.team_out[team] && infos.turn_id_by_player[team] > 0);
}
bool field::can_be_attacked_directly(uint8_t team) const {
	return can_be_attacked(team) && (!is_multi() || core.battle_tokens[team] == 0);
}
bool field::choose_attacked_team(Processors::BattleCommand& arg) {
	core.attacked_team = PLAYER_NONE;
	core.attack_player = FALSE;
	arg.attack_teams.clear();
	for(const uint8_t team : opposing(infos.turn_player, true)) {
		core.attacked_team = team;
		card_vector targets;
		get_attack_target(core.attacker, &targets, core.chain_attack, true);
		if(core.attacker->direct_attackable || std::any_of(targets.begin(), targets.end(), [team](const card* pcard) { return pcard->current.controler == team; }))
			arg.attack_teams.push_back(team);
	}
	core.attacked_team = PLAYER_NONE;
	if(arg.attack_teams.size() > 1) {
		auto message = pduel->new_message(MSG_HINT);
		message->write<uint8_t>(HINT_SELECTMSG);
		message->write<uint8_t>(infos.turn_player);
		message->write<uint64_t>(TEAM_ASK_ATTACK);
		core.select_options.clear();
		for(const uint8_t team : arg.attack_teams)
			core.select_options.push_back(TEAM_OPTION(team));
		emplace_process<Processors::SelectOption>(infos.turn_player);
		return false;
	}
	if(!arg.attack_teams.empty())
		core.attacked_team = arg.attack_teams.front();
	arg.attack_team_chosen = true;
	return true;
}
void field::battle_token_message(uint8_t team) {
	auto message = pduel->new_message(MSG_TEAM_TOKEN);
	message->write<uint8_t>(team);
	message->write<uint8_t>(core.battle_tokens[team] != 0);
}
// End of a turn: every team that was attacked is protected until its own next End Phase
void field::give_battle_tokens() {
	const auto attacked = std::exchange(core.attacked_this_turn, uint8_t{ 0 });
	for(const uint8_t team : teams()) {
		if(!(attacked & (1u << team_index(team))))
			continue;
		if(!std::exchange(core.battle_tokens[team], uint8_t{ 1 }))
			battle_token_message(team);
	}
}
// The turn player's own token ends in their End Phase, whoever gave it
void field::end_battle_token(uint8_t team) {
	if(is_team(team) && std::exchange(core.battle_tokens[team], uint8_t{ 0 }))
		battle_token_message(team);
}
// The next team's turn
uint8_t field::pass_turn(uint8_t team) const {
	return is_multi() ? next_team(team) : static_cast<uint8_t>(1 - team);
}

// ---- Elimination

// Marks the teams that have lost. True if that ends the duel.
bool field::check_eliminations() {
	auto win = [this](uint8_t team, uint8_t reason) {
		auto message = pduel->new_message(MSG_WIN);
		message->write<uint8_t>(team);
		message->write<uint8_t>(reason);
		std::fill(std::begin(core.overdraw), std::end(core.overdraw), false);
		core.win_player = 5;
		core.win_reason = 0;
		return true;
	};
	uint8_t reason = 0, remaining = PLAYER_NONE, count = 0;
	for(const uint8_t team : teams()) {
		if(!core.team_leaving[team]) {
			if(core.team_surrendered[team])
				core.team_leaving[team] = 4;
			else if(player[team].lp <= 0 && !team_cannot_lose(team, EFFECT_CANNOT_LOSE_LP))
				core.team_leaving[team] = 1;
			else if(core.overdraw[team] && !team_cannot_lose(team, EFFECT_CANNOT_LOSE_DECK))
				core.team_leaving[team] = 2;
		}
		if(core.team_leaving[team])
			reason = core.team_leaving[team];
		else {
			remaining = team;
			++count;
		}
	}
	if(core.win_player != 5)
		return win(core.win_player, core.win_reason);
	// Nobody has to be marked now: the last team may already be alone
	if(count <= 1)
		return win(remaining, reason == 3 ? core.win_reason : reason ? reason : 1);
	return false;
}
void field::eliminate_team(uint8_t team) {
	{
		auto message = pduel->new_message(MSG_TEAM_OUT);
		message->write<uint8_t>(team);
		message->write<uint8_t>(core.team_leaving[team]);
	}
	take_out_cards(team, true);
	core.team_out[team] = true;
	core.battle_tokens[team] = 0;
	core.shown_conditions[team].clear();
	// What its cards left behind for the rest of the duel ends too, except the watchers scripts share
	std::vector<effect*> lingering;
	for(const auto& it : effects.indexer) {
		auto* peffect = it.first;
		if(peffect->is_flag(EFFECT_FLAG_FIELD_ONLY) && peffect->effect_owner == team && !peffect->global_watcher)
			lingering.push_back(peffect);
	}
	std::sort(lingering.begin(), lingering.end(), [](const effect* a, const effect* b) { return a->id < b->id; });
	for(auto& peffect : lingering)
		remove_effect(peffect);
	auto from_team = [&](const chain& ch) {
		return ch.triggering_player == team || (!ch.triggering_effect->is_flag(EFFECT_FLAG_FIELD_ONLY) && ch.triggering_effect->get_handler()->owner == team);
	};
	for(auto* list : { &core.new_fchain, &core.new_fchain_s, &core.new_fchain_b, &core.new_ochain, &core.new_ochain_s, &core.new_ochain_b,
	                   &core.new_ochain_h, &core.new_chains, &core.ignition_priority_chains, &core.delayed_continuous_tp, &core.delayed_continuous_ntp })
		list->remove_if(from_team);
	for(auto* list : { &core.delayed_quick, &core.delayed_quick_tmp }) {
		for(auto it = list->begin(); it != list->end();) {
			auto rm = it++;
			if(rm->first->get_handler_player() == team || rm->first->get_handler_player() == PLAYER_NONE)
				list->erase(rm);
		}
	}
	for(auto it = core.quick_f_chain.begin(); it != core.quick_f_chain.end();) {
		auto rm = it++;
		if(from_team(rm->second))
			core.quick_f_chain.erase(rm);
	}
	if(infos.turn_player == team)
		core.force_turn_end = true;
	core.re_adjust = true;
}
// Its own cards leave the duel wherever they are, except those in its Graveyard and its banished ones: the
// other teams can still use these. Other teams' cards it was using, or that were attached to or equipped to
// a leaving card, go to their owners.
// `leaving` false: the team was out already, and an effect sent something to its hand, Deck or field.
void field::take_out_cards(uint8_t team, bool leaving) {
	std::vector<card*> gone, returned;
	auto sort_out = [&](card* pcard, auto& self) -> void {
		if(std::find(gone.begin(), gone.end(), pcard) != gone.end() || std::find(returned.begin(), returned.end(), pcard) != returned.end())
			return;
		(pcard->owner == team || (pcard->data.type & TYPE_TOKEN) ? gone : returned).push_back(pcard);
		for(auto& material : pcard->xyz_materials)
			self(material, self);
		for(auto& equip : pcard->equiping_cards)
			self(equip, self);
	};
	for(uint32_t i = 0; i < team_count; ++i) {
		const auto side = team_id(i);
		auto& lists = player[side];
		for(auto* list : { &lists.list_mzone, &lists.list_szone, &lists.list_hand, &lists.list_main, &lists.list_extra }) {
			for(auto& pcard : *list) {
				if(!pcard)
					continue;
				if(side == team || (leaving && pcard->owner == team))
					sort_out(pcard, sort_out);
				if(!leaving)
					continue;
				for(auto& material : pcard->xyz_materials) {
					if(material->owner == team)
						sort_out(material, sort_out);
				}
			}
		}
	}
	if(gone.empty() && returned.empty())
		return;
	auto detach = [&](card* pcard) {
		pcard->unequip();
		const auto equips = pcard->equiping_cards;
		for(auto& equip : equips)
			equip->unequip();
		pcard->clear_card_target();
		if(pcard->overlay_target)
			pcard->overlay_target->xyz_remove(pcard);
	};
	for(auto& pcard : returned) {
		const bool to_extra = (pcard->data.type & TYPE_PENDULUM) && (pcard->current.location & LOCATION_ONFIELD);
		const uint8_t location = to_extra ? LOCATION_EXTRA : LOCATION_GRAVE;
		auto message = pduel->new_message(MSG_MOVE);
		message->write<uint32_t>(pcard->data.code);
		message->write(pcard->get_info_location());
		detach(pcard);
		pcard->enable_field_effect(false);
		pcard->reset(RESET_LEAVE | RESET_TOGRAVE, RESET_EVENT);
		pcard->current.reason = REASON_RULE;
		pcard->current.reason_effect = nullptr;
		pcard->current.reason_player = PLAYER_NONE;
		pcard->current.position = POS_FACEUP;
		if(pcard->current.location)
			move_card(pcard->owner, pcard, location, 0);
		else
			add_card(pcard->owner, pcard, location, 0);
		pcard->current.position = POS_FACEUP;
		pcard->enable_field_effect(true);
		message->write(pcard->get_info_location());
		message->write<uint32_t>(pcard->current.reason);
	}
	// The client takes the hidden piles of a team that goes out away itself; name the rest
	std::vector<card*> named;
	std::copy_if(gone.begin(), gone.end(), std::back_inserter(named), [&](const card* pcard) {
		return !leaving || pcard->overlay_target || (pcard->current.location & LOCATION_ONFIELD) || pcard->current.controler != team;
	});
	for(size_t start = 0; start < named.size(); start += 255) {
		const auto count = std::min<size_t>(named.size() - start, 255);
		auto message = pduel->new_message(MSG_REMOVE_CARDS);
		message->write<uint32_t>(static_cast<uint32_t>(count));
		for(size_t i = 0; i < count; ++i)
			message->write(named[start + i]->get_info_location());
	}
	const auto shuffle_disabled = std::exchange(core.shuffle_check_disabled, true);
	for(auto& pcard : gone) {
		detach(pcard);
		remove_unique_card(pcard);
		pcard->enable_field_effect(false);
		pcard->cancel_field_effect();
		remove_card(pcard);
	}
	core.shuffle_check_disabled = shuffle_disabled;
	core.re_adjust = true;
}
