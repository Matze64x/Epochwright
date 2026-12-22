#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "sim/world.hpp"

// Rows from the top (the highest second coordinate) to the bottom: '.' is land, '~' water, '#' an obstacle on land and ' ' is
// outside of the map. The obstacles become entities of nature, of type 0.
sim::Setup make_setup(const std::vector<std::string_view>& rows);
// land everywhere
sim::Setup make_empty_setup(uint32_t size);

constexpr sim::EntityType obstacle_type{.medium = sim::Medium::Land, .speed = {}, .turn_rate = {}, .radius = sim::Fixed::from_ratio(1, 2), .obstacle_size = 1};
constexpr sim::EntityType walker_type{.medium = sim::Medium::Land, .speed = sim::Fixed::from_ratio(1, 10), .turn_rate = sim::Fixed::from_ratio(1, 2), .radius = sim::Fixed::from_ratio(1, 4), .obstacle_size = 0};
constexpr sim::EntityType ship_type{.medium = sim::Medium::Water, .speed = sim::Fixed::from_ratio(1, 10), .turn_rate = sim::Fixed::from_ratio(1, 10), .radius = sim::Fixed::from_ratio(1, 2), .obstacle_size = 0};
constexpr sim::EntityType plane_type{.medium = sim::Medium::Air, .speed = sim::Fixed::from_ratio(1, 2), .turn_rate = sim::Fixed::from_ratio(1, 5), .radius = sim::Fixed::from_ratio(1, 2), .obstacle_size = 0};
// in the setups above
constexpr uint32_t obstacle = 0;
constexpr uint32_t walker = 1;
constexpr uint32_t ship = 2;
constexpr uint32_t plane = 3;

// the center of a cell
sim::Vec2 at(int64_t x, int64_t y);
// returns the id of the new entity
sim::EntityId add_entity(sim::Setup& setup, uint32_t type, sim::Vec2 position, sim::PlayerId player = 1);
