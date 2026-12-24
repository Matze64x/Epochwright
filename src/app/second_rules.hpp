#pragma once

#include <memory>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/second_game.hpp"

namespace app
{
// Empire Earth II in the form of the first game, so that everything that shows and plays that one works with it. Its units, costs and
// research are those of its tables. What our game doesn't have, such as tech points, is replaced by something that it has.
struct SecondGame
{
	GameData data;
	// refer to the data
	GameRules rules;
};

// throws if the tables lack something that every game needs
std::unique_ptr<const SecondGame> load_second_game(std::shared_ptr<const SecondGameModels> tables);
} // namespace app
