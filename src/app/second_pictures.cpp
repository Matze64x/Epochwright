#include "app/second_pictures.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace app
{
namespace
{
using Pair = std::pair<std::string_view, std::string_view>;

constexpr auto pictures = std::to_array<Pair>({
	{"textures/act_rallypoint", "icon_unitact_move"},
	{"textures/act_attackground", "icon_unitact_attackMove"},
	{"textures/act_explore", "icon_unitact_explore"},
	{"textures/act_patrol", "icon_unitact_patrol"},
	{"textures/act_sentry", "icon_unitact_guard"},
	{"textures/act_stop", "icon_unitact_stop"},
	{"textures/act_unloadtransport", "icon_unitact_unload"},
	{"textures/act_paratroopdrop_11t", "icon_unitact_ungarrison"},
	{"textures/act_locked", "icon_unitact_gate_lock"},
	{"textures/act_unlocked", "icon_unitact_gate_unlock"},
	{"textures/ub_aggressive_up", "icon_stance_aggressive"},
	{"textures/ub_aggressive_down", "icon_stance_aggressive"},
	{"textures/ub_defend_up", "icon_stance_defensive"},
	{"textures/ub_defend_down", "icon_stance_defensive"},
	{"textures/ub_scout_up", "icon_stance_holdfire"},
	{"textures/ub_scout_down", "icon_stance_holdfire"},
	{"textures/ub_stand ground_up", "icon_stance_holdposition"},
	{"textures/but_icbm_15t", "icon_unitact_nuke"},
	// mouse pointers
	{"textures/normal pointer.tga", "cursor_normal"},
	{"textures/attack pointer.tga", "cursor_attack"},
	{"textures/attack ground pointer.tga", "cursor_attackmove"},
	{"textures/convert pointer.tga", "cursor_convert"},
	{"textures/gather pointer.tga", "cursor_gather"},
	{"textures/build pointer.tga", "cursor_build"},
	{"textures/board transport pointer.tga", "cursor_garrison"},
	{"textures/leave transport pointer.tga", "cursor_ungarrison"},
	{"textures/invalid pointer.tga", "cursor_invalid"}
});
} // namespace

std::string find_second_picture(std::string_view name)
{
	const auto found = std::ranges::find(pictures, name, &Pair::first);
	if (found != pictures.end()) return std::string(found->second);
	// "textures/but_sellFood"
	for (const std::string_view prefix : {"textures/but_sell", "textures/but_buy"})
	{
		if (name.starts_with(prefix)) return "icon_resource_" + std::string(name.substr(prefix.size()));
	}
	return std::string(name);
}
} // namespace app
