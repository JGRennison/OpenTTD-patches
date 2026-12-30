/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file tunnelbridge_cmd.cpp This file deals with tunnels and bridges (non-gui stuff).
 * @todo separate this file into two.
 */

#include "stdafx.h"
#include "newgrf_object.h"
#include "viewport_func.h"
#include "command_func.h"
#include "town.h"
#include "train.h"
#include "ship.h"
#include "roadveh.h"
#include "pathfinder/yapf/yapf_cache.h"
#include "pathfinder/water_regions.h"
#include "newgrf_sound.h"
#include "autoslope.h"
#include "tunnelbridge_map.h"
#include "tunnelbridge_cmd.h"
#include "bridge_signal_map.h"
#include "tunnel_base.h"
#include "strings_func.h"
#include "date_func.h"
#include "clear_func.h"
#include "vehicle_func.h"
#include "vehicle_gui.h"
#include "sound_func.h"
#include "tunnelbridge.h"
#include "cheat_type.h"
#include "elrail_func.h"
#include "pbs.h"
#include "company_base.h"
#include "newgrf_railtype.h"
#include "newgrf_roadtype.h"
#include "object_base.h"
#include "water.h"
#include "company_gui.h"
#include "viewport_func.h"
#include "station_map.h"
#include "industry_map.h"
#include "object_map.h"
#include "newgrf_station.h"
#include "station_func.h"
#include "tracerestrict.h"
#include "newgrf_roadstop.h"
#include "newgrf_newsignals.h"
#include "spritecache.h"
#include "debug.h"
#include "landscape_cmd.h"
#include "terraform_cmd.h"
#include "tile_cmd.h"
#include "depot_bridge.h"
#include "rail_settings.h"
#include "road_layout_func.h"

#include "table/strings.h"
#include "table/bridge_land.h"

#include "safeguards.h"


BridgeSpec _bridge[MAX_BRIDGES]; ///< The specification of all bridges.
TileIndex _build_tunnel_endtile; ///< The end of a tunnel; as hidden return from the tunnel build command for GUI purposes.

/** Z position of the bridge sprites relative to bridge height (downwards) */
static const int BRIDGE_Z_START = 3;

extern void DrawTrackBits(TileInfo *ti, TrackBits track);
extern void DrawRoadBitsTunnelBridge(TileInfo *ti);
extern const std::array<NonSteepSlopeIndexArray<RoadBits>, 2> _invalid_tileh_slopes_road;

extern CommandCost IsRailStationBridgeAboveOk(TileIndex tile, const StationSpec *statspec, StationType station_type, uint8_t layout, BridgeAboveInfo bridge_above);
extern CommandCost IsRoadStopBridgeAboveOK(TileIndex tile, const RoadStopSpec *spec, StationType station_type, bool drive_through, DiagDirection entrance, BridgeAboveInfo bridge_above);
extern CommandCost IsDockBridgeAboveOK(TileIndex tile, BridgeAboveInfo bridge_above);
extern CommandCost IsLockBridgeAboveOK(TileIndex tile, LockPart lock_part, DiagDirection dir, BridgeAboveInfo bridge_above);

/**
 * Mark bridge tiles dirty.
 * Note: The bridge does not need to exist, everything is passed via parameters.
 * @param begin Start tile.
 * @param end End tile.
 * @param direction Direction from \a begin to \a end.
 * @param bridge_height Bridge height level.
 */
void MarkBridgeDirty(TileIndex begin, TileIndex end, DiagDirection direction, uint bridge_height, ViewportMarkDirtyFlags flags)
{
	TileIndexDiff delta = TileOffsByDiagDir(direction);
	for (TileIndex t = begin; t != end; t += delta) {
		MarkTileDirtyByTile(t, flags, bridge_height - TileHeight(t));
	}
	MarkTileDirtyByTile(end, flags);
}

/**
 * Mark bridge tiles dirty.
 * @param tile Bridge head.
 * @param end Other end bridge head.
 * @param flags To tell if an update is relevant or not (for example, animations in map mode are not)
 */
void MarkBridgeDirty(TileIndex tile, TileIndex end, ViewportMarkDirtyFlags flags)
{
	MarkBridgeDirty(tile, end, GetTunnelBridgeDirection(tile), GetBridgeHeight(tile), flags);
}

/**
 * Mark bridge or tunnel tiles dirty.
 * @param tile Bridge head or tunnel entrance.
 * @param end Other end bridge head or tunnel entrance.
 * @param flags To tell if an update is relevant or not (for example, animations in map mode are not)
 */
void MarkBridgeOrTunnelDirty(TileIndex tile, TileIndex end, ViewportMarkDirtyFlags flags)
{
	if (IsBridge(tile)) {
		MarkBridgeDirty(tile, end, flags);
	} else {
		MarkTileDirtyByTile(tile, flags);
		MarkTileDirtyByTile(end, flags);
	}
}

/**
 * Mark bridge or tunnel tiles dirty on tunnel/bridge head reservation change
 * @param tile Bridge head or tunnel entrance.
 * @param flags To tell if an update is relevant or not (for example, animations in map mode are not)
 */
void MarkBridgeOrTunnelDirtyOnReservationChange(TileIndex tile, ViewportMarkDirtyFlags flags)
{
	if (IsTunnelBridgeSignalSimulationBidirectional(tile)) {
		/* Redraw whole bridge/tunnel */
		MarkBridgeOrTunnelDirty(tile, GetOtherTunnelBridgeEnd(tile), flags);
	} else if (IsTunnelBridgeWithSignalSimulation(tile)) {
		if (IsBridge(tile)) {
			MarkTileDirtyByTile(tile, flags);
		} else {
			MarkTileGroundDirtyByTile(tile, flags);
		}
	} else if (IsBridge(tile)) {
		MarkBridgeDirty(tile, GetOtherTunnelBridgeEnd(tile), flags);
	} else {
		MarkTileGroundDirtyByTile(tile, flags);
	}
}

uint GetBestTunnelBridgeSignalSimulationSpacing(TileIndex begin, TileIndex end, int target)
{
	if (target <= 2) return target;
	int length = GetTunnelBridgeLength(begin, end);
	if (target > length || ((length + 1) % target) == 0) return target;

	int lower = target - (target / 4);
	int upper = std::min<int>(16, target + (target / 3));

	if ((target * 2) >= length) {
		/* See whether signal would be better in the middle */
		lower = (length + 1) / 2;
	}

	int best_gap = -1;
	int best_spacing = 0;
	for (int i = lower; i <= upper; i++) {
		int gap = length % i;
		if (gap > best_gap) {
			best_gap = gap;
			best_spacing = i;
		}
	}
	return best_spacing;
}

/**
 * Get number of signals on bridge or tunnel with signal simulation.
 * @param begin The begin of the tunnel or bridge.
 * @param end   The end of the tunnel or bridge.
 * @pre IsTunnelBridgeWithSignalSimulation(begin)
 */
uint GetTunnelBridgeSignalSimulationSignalCount(TileIndex begin, TileIndex end)
{
	uint result = 2 + (GetTunnelBridgeLength(begin, end) / GetTunnelBridgeSignalSimulationSpacing(begin));
	if (IsTunnelBridgeSignalSimulationBidirectional(begin)) result *= 2;
	return result;
}

/** Reset the data been eventually changed by the grf loaded. */
void ResetBridges()
{
	std::ranges::copy(_orig_bridge, std::begin(_bridge));
}

/**
 * Calculate the price factor for building a long bridge.
 * Basically the cost delta is 1,1, 1, 2,2, 3,3,3, 4,4,4,4, 5,5,5,5,5, 6,6,6,6,6,6,  7,7,7,7,7,7,7,  8,8,8,8,8,8,8,8,
 * @param length Length of the bridge.
 * @return Price factor for the bridge.
 */
int CalcBridgeLenCostFactor(int length)
{
	if (length < 2) return length;

	length -= 2;
	int sum = 2;
	for (int delta = 1;; delta++) {
		for (int count = 0; count < delta; count++) {
			if (length == 0) return sum;
			sum += delta;
			length--;
		}
	}
}

/**
 * Get the foundation for a bridge.
 * @param tileh The slope to build the bridge on.
 * @param axis The axis of the bridge entrance.
 * @return The foundation required.
 */
Foundation GetBridgeFoundation(Slope tileh, Axis axis)
{
	if (tileh == SLOPE_FLAT ||
			((tileh == SLOPE_NE || tileh == SLOPE_SW) && axis == Axis::X) ||
			((tileh == SLOPE_NW || tileh == SLOPE_SE) && axis == Axis::Y)) return Foundation::None;

	return (HasSlopeHighestCorner(tileh) ? InclinedFoundation(axis) : FlatteningFoundation(tileh));
}

/**
 * Determines if the track on a bridge ramp is flat or goes up/down.
 *
 * @param tileh Slope of the tile under the bridge head
 * @param axis Orientation of bridge
 * @return true iff the track is flat.
 */
bool HasBridgeFlatRamp(Slope tileh, Axis axis)
{
	ApplyFoundationToSlope(GetBridgeFoundation(tileh, axis), tileh);
	/* If the foundation slope is flat the bridge has a non-flat ramp and vice versa. */
	return (tileh != SLOPE_FLAT);
}

/**
 * Test if bridge piece uses a custom sprite table.
 * @param bridge_type Bridge type.
 * @param piece Bridge piece.
 * @return True iff a custom sprite table is used for the bridge piece.
 */
static bool BridgeHasCustomSpriteTable(BridgeType bridge_type, BridgePieces piece)
{
	assert(piece < NUM_BRIDGE_PIECES);
	const BridgeSpec *bridge = GetBridgeSpec(bridge_type);
	return piece < bridge->sprite_table.size() && !bridge->sprite_table[piece].empty();
}

/**
 * Get the sprite table for a rail/road bridge piece.
 * @param bridge_type Bridge type.
 * @param piece Bridge piece.
 * @return Sprite table for the bridge piece.
 */
static std::span<const PalSpriteID> GetBridgeSpriteTable(BridgeType bridge_type, BridgePieces piece)
{
	const BridgeSpec *bridge = GetBridgeSpec(bridge_type);
	assert(piece < NUM_BRIDGE_PIECES);
	if (piece < bridge->sprite_table.size() && !bridge->sprite_table[piece].empty()) return bridge->sprite_table[piece];

	return _bridge_sprite_table[bridge_type][piece];
}


/**
 * Determines the foundation for the bridge head, and tests if the resulting slope is valid.
 *
 * @param bridge_piece Direction of the bridge head.
 * @param axis Axis of the bridge
 * @param tileh Slope of the tile under the north bridge head; returns slope on top of foundation
 * @param z TileZ corresponding to tileh, gets modified as well
 * @return Error or cost for bridge foundation
 */
static CommandCost CheckBridgeSlope(BridgePieces bridge_piece, Axis axis, Slope &tileh, int &z)
{
	assert(bridge_piece == BRIDGE_PIECE_NORTH || bridge_piece == BRIDGE_PIECE_SOUTH);

	Foundation f = GetBridgeFoundation(tileh, axis);
	z += ApplyFoundationToSlope(f, tileh);

	Slope valid_inclined;
	if (bridge_piece == BRIDGE_PIECE_NORTH) {
		valid_inclined = (axis == Axis::X ? SLOPE_NE : SLOPE_NW);
	} else {
		valid_inclined = (axis == Axis::X ? SLOPE_SW : SLOPE_SE);
	}
	if ((tileh != SLOPE_FLAT) && (tileh != valid_inclined)) return CMD_ERROR;

	if (f == Foundation::None) return CommandCost();

	return CommandCost(ExpensesType::Construction, _price[Price::BuildFoundation]);
}

/**
 * Is a bridge of the specified type and length available?
 * @param bridge_type Wanted type of bridge.
 * @param bridge_len  Wanted length of the bridge.
 * @param flags       Type of operation.
 * @return A succeeded (the requested bridge is available) or failed (it cannot be built) command.
 */
CommandCost CheckBridgeAvailability(BridgeType bridge_type, uint bridge_len, DoCommandFlags flags)
{
	if (flags.Test(DoCommandFlag::QueryCost)) {
		if (bridge_len <= _settings_game.construction.max_bridge_length) return CommandCost();
		return CommandCost(STR_ERROR_BRIDGE_TOO_LONG);
	}

	if (bridge_type >= MAX_BRIDGES) return CMD_ERROR;

	const BridgeSpec *b = GetBridgeSpec(bridge_type);
	if (b->avail_year > CalTime::CurYear()) return CMD_ERROR;

	uint max = std::min(b->max_length, _settings_game.construction.max_bridge_length);

	if (b->min_length > bridge_len) return CMD_ERROR;
	if (bridge_len <= max) return CommandCost();
	return CommandCost(STR_ERROR_BRIDGE_TOO_LONG);
}

bool MayTownBuildBridgeType(BridgeType bridge_type)
{
	if (bridge_type >= MAX_BRIDGES) return false;

	const BridgeSpec *b = GetBridgeSpec(bridge_type);
	return !HasBit(b->ctrl_flags, BSCF_NOT_AVAILABLE_TOWN);
}

/**
 * Calculate the base cost of clearing a tunnel/bridge per tile.
 * @param tile Start tile of the tunnel/bridge.
 * @param base_price The base cost for clearing the tile.
 * @return How much clearing this tunnel/bridge costs per tile.
 */
static Money TunnelBridgeClearCost(TileIndex tile, Price base_price)
{
	Money base_cost = _price[base_price];

	/* Add the cost of the transport that is on the tunnel/bridge. */
	switch (GetTunnelBridgeTransportType(tile)) {
		case TransportType::Road: {
			RoadType road_rt = GetRoadTypeRoad(tile);
			RoadType tram_rt = GetRoadTypeTram(tile);

			auto check_rtt = [&](RoadTramType rtt) -> bool {
				return IsTunnel(tile) || DiagDirToRoadBits(GetTunnelBridgeDirection(tile)).Any(GetCustomBridgeHeadRoadBits(tile, rtt));
			};

			if (road_rt != INVALID_ROADTYPE && check_rtt(RoadTramType::Road)) {
				base_cost += 2 * RoadClearCost(road_rt);
			}
			if (tram_rt != INVALID_ROADTYPE && check_rtt(RoadTramType::Tram)) {
				base_cost += 2 * RoadClearCost(tram_rt);
			}
		} break;

		case TransportType::Rail: base_cost += RailClearCost(GetRailType(tile)); break;
		/* Aqueducts have their own clear price. */
		case TransportType::Water: base_cost = _price[Price::ClearAqueduct]; break;
		default: break;
	}

	return base_cost;
}

/**
 * Return a filled in BridgeAboveInfo for a tile underneath an existing bridge.
 * @param tile Tile
 * @pre IsBridgeAbove(tile)
 * @return filled in BridgeAboveInfo.
 */
BridgeAboveInfo GetBridgeAboveInfo(TileIndex tile)
{
	TileIndex southern_bridge_end = GetSouthernBridgeEnd(tile);
	TileIndex northern_bridge_end = GetNorthernBridgeEnd(tile);
	return {
		.northern_end = northern_bridge_end,
		.southern_end = southern_bridge_end,
		.height = GetBridgeHeight(southern_bridge_end),
		.bridge_type = GetBridgeType(southern_bridge_end),
		.transport_type = GetTunnelBridgeTransportType(southern_bridge_end),
	};
}

/**
 * Build a Bridge
 * @param flags type of operation
 * @param tile_end end tile
 * @param tile_start start tile
 * @param transport_type transport type.
 * @param bridge_type bridge type (hi bh)
 * @param road_rail_type rail type or road types.
 * @param build_flags build bridge flags.
 * @return the cost of this operation or an error
 */
CommandCost CmdBuildBridge(DoCommandFlags flags, TileIndex tile_end, TileIndex tile_start, TransportType transport_type, BridgeType bridge_type, uint8_t road_rail_type, BuildBridgeFlags build_flags)
{
	CompanyID company = _current_company;

	RailType railtype = INVALID_RAILTYPE;
	RoadType roadtype = INVALID_ROADTYPE;

	for (TileIndex t : {tile_start, tile_end}) {
		if (!IsValidTile(t)) return CommandCost(STR_ERROR_BRIDGE_THROUGH_MAP_BORDER);
		/* User cannot modify height of tiles with one coordinate equal to zero, they are always at the sea level, and you can't build bridge in the sea.
		 * Furthermore, they are void tiles unless map is infinite water. If we don't return for them here, we will still fail as their slope is invalid. */
		if (TileX(t) == 0 || TileY(t) == 0) return CommandCost(transport_type == TransportType::Water ? STR_ERROR_BRIDGE_THROUGH_MAP_BORDER : STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP);
	}

	/* type of bridge */
	switch (transport_type) {
		case TransportType::Road:
			roadtype = (RoadType)road_rail_type;
			if (!ValParamRoadType(roadtype)) return CMD_ERROR;
			break;

		case TransportType::Rail:
			railtype = (RailType)road_rail_type;
			if (!ValParamRailType(railtype)) return CMD_ERROR;
			break;

		case TransportType::Water:
			break;

		default:
			/* Airports don't have bridges. */
			return CMD_ERROR;
	}

	if (flags.Test(DoCommandFlag::Town) && !(MayTownModifyRoad(tile_start) && MayTownModifyRoad(tile_end))) return CMD_ERROR;

	if (company == OWNER_DEITY) {
		if (transport_type != TransportType::Road) return CMD_ERROR;
		const Town *town = CalcClosestTownFromTile(tile_start);

		company = OWNER_TOWN;

		/* If we are not within a town, we are not owned by the town */
		if (town == nullptr || DistanceSquare(tile_start, town->xy) > town->cache.squared_town_zone_radius[to_underlying(HouseZone::TownEdge)]) {
			company = OWNER_NONE;
		}
	}

	if (tile_start == tile_end) {
		return CommandCost(STR_ERROR_CAN_T_START_AND_END_ON);
	}

	Axis direction;
	if (TileX(tile_start) == TileX(tile_end)) {
		direction = Axis::Y;
	} else if (TileY(tile_start) == TileY(tile_end)) {
		direction = Axis::X;
	} else {
		return CommandCost(STR_ERROR_START_AND_END_MUST_BE_IN);
	}

	if (tile_end < tile_start) std::swap(tile_start, tile_end);

	uint bridge_len = GetTunnelBridgeLength(tile_start, tile_end);
	if (transport_type != TransportType::Water) {
		/* set and test bridge length, availability */
		CommandCost ret = CheckBridgeAvailability(bridge_type, bridge_len, flags);
		if (ret.Failed()) return ret;
		if (HasFlag(build_flags, BuildBridgeFlags::ScriptCommand) && HasBit(GetBridgeSpec(bridge_type)->ctrl_flags, BSCF_NOT_AVAILABLE_AI_GS)) return CMD_ERROR;
	} else {
		if (bridge_len > _settings_game.construction.max_bridge_length) return CommandCost(STR_ERROR_BRIDGE_TOO_LONG);
	}
	bridge_len += 2; // begin and end tiles/ramps

	auto [tileh_start, z_start] = GetTileSlopeZ(tile_start);
	auto [tileh_end, z_end] = GetTileSlopeZ(tile_end);

	CommandCost terraform_cost_north = CheckBridgeSlope(BRIDGE_PIECE_NORTH, direction, tileh_start, z_start);
	CommandCost terraform_cost_south = CheckBridgeSlope(BRIDGE_PIECE_SOUTH, direction, tileh_end,   z_end);

	/* Aqueducts can't be built of flat land. */
	if (transport_type == TransportType::Water && (tileh_start == SLOPE_FLAT || tileh_end == SLOPE_FLAT)) return CommandCost(STR_ERROR_LAND_SLOPED_IN_WRONG_DIRECTION);
	if (z_start != z_end) return CommandCost(STR_ERROR_BRIDGEHEADS_NOT_SAME_HEIGHT);

	const BridgeAboveInfo bridge_above{
		.northern_end = tile_start,
		.southern_end = tile_end,
		.height = z_start + 1,
		.bridge_type = bridge_type,
		.transport_type = transport_type
	};

	CommandCost cost(ExpensesType::Construction);
	Owner owner;
	bool is_new_owner;
	bool is_upgrade = false;
	std::vector<Train *> vehicles_affected;
	if (IsBridgeTile(tile_start) && IsBridgeTile(tile_end) &&
			GetOtherBridgeEnd(tile_start) == tile_end &&
			GetTunnelBridgeTransportType(tile_start) == transport_type) {
		/* Replace a current bridge. */

		/* If this is a railway bridge, make sure the railtypes match. */
		if (transport_type == TransportType::Rail && GetRailType(tile_start) != railtype) {
			return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
		}

		/* If this is a road bridge, make sure the roadtype matches. */
		if (transport_type == TransportType::Road) {
			RoadType start_existing_rt = GetRoadType(tile_start, GetRoadTramType(roadtype));
			RoadType end_existing_rt = GetRoadType(tile_end, GetRoadTramType(roadtype));
			if ((start_existing_rt != roadtype && start_existing_rt != INVALID_ROADTYPE) || (end_existing_rt != roadtype && end_existing_rt != INVALID_ROADTYPE)) {
				return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
			}
		}

		if (!flags.Test(DoCommandFlag::QueryCost)) {
			/* Do not replace the bridge with the same bridge type. */
			if ((bridge_type == GetBridgeType(tile_start)) && (transport_type != TransportType::Road || (GetRoadType(tile_start, GetRoadTramType(roadtype)) == roadtype && GetRoadType(tile_end, GetRoadTramType(roadtype)) == roadtype))) {
				return CommandCost(STR_ERROR_ALREADY_BUILT);
			}

			/* Do not replace town bridges with lower speed bridges, unless in scenario editor. */
			if (IsTileOwner(tile_start, OWNER_TOWN) && _game_mode != GameMode::Editor) {
				Town *t = ClosestTownFromTile(tile_start, UINT_MAX);
				if (t == nullptr) return CMD_ERROR;

				if (GetBridgeSpec(bridge_type)->speed < GetBridgeSpec(GetBridgeType(tile_start))->speed) {
					return CommandCostWithParam(STR_ERROR_LOCAL_AUTHORITY_REFUSES_TO_ALLOW_THIS, t->index);
				} else {
					ChangeTownRating(t, RATING_TUNNEL_BRIDGE_UP_STEP, RATING_MAXIMUM, flags);
				}
			}
		}

		/* Do not allow replacing another company's bridges. */
		if (!IsTileOwner(tile_start, company) && !IsTileOwner(tile_start, OWNER_TOWN) && !IsTileOwner(tile_start, OWNER_NONE)) {
			return CommandCost(STR_ERROR_AREA_IS_OWNED_BY_ANOTHER);
		}

		if (transport_type == TransportType::Rail && _settings_game.vehicle.train_braking_model == TBM_REALISTIC && GetBridgeSpec(bridge_type)->speed < GetBridgeSpec(GetBridgeType(tile_start))->speed) {
			CommandCost ret = CheckTrainInTunnelBridgePreventsTrackModification(tile_start, tile_end);
			if (ret.Failed()) return ret;
			for (TileIndex t : { tile_start, tile_end }) {
				TrackBits reserved = GetBridgeReservationTrackBits(t);
				Track track;
				while ((track = RemoveFirstTrack(&reserved)) != INVALID_TRACK) {
					Train *v = GetTrainForReservation(t, track);
					if (v != nullptr) {
						CommandCost ret = CheckTrainReservationPreventsTrackModification(v);
						if (ret.Failed()) return ret;
						if (flags.Test(DoCommandFlag::Execute)) {
							FreeTrainTrackReservation(v);
							vehicles_affected.push_back(v);
						}
					}
				}
			}
		}

		/* The cost of clearing the current bridge. */
		cost.AddCost(bridge_len * TunnelBridgeClearCost(tile_start, Price::ClearBridge));
		owner = GetTileOwner(tile_start);

		/* If bridge belonged to bankrupt company, it has a new owner now */
		is_new_owner = (owner == OWNER_NONE);
		if (is_new_owner) owner = company;

		/* Check if the new bridge is compatible with tiles underneath. */
		TileIndexDiff delta = (direction == Axis::X ? TileDiffXY(1, 0) : TileDiffXY(0, 1));
		for (TileIndex tile = tile_start + delta; tile != tile_end; tile += delta) {
			if (IsTileType(tile, TileType::Station)) {
				const StationType station_type = GetStationType(tile);
				switch (station_type) {
					case StationType::Rail:
					case StationType::RailWaypoint: {
						CommandCost ret = IsRailStationBridgeAboveOk(tile, GetStationSpec(tile), station_type, GetStationGfx(tile), bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							ret = Command<Commands::LandscapeClear>::Do(flags, tile);
							if (ret.Failed()) return ret;
						}
						break;
					}

					case StationType::Bus:
					case StationType::Truck:
					case StationType::RoadWaypoint: {
						CommandCost ret = IsRoadStopBridgeAboveOK(tile, GetRoadStopSpec(tile), station_type, IsDriveThroughStopTile(tile),
								IsDriveThroughStopTile(tile) ? AxisToDiagDir(GetDriveThroughStopAxis(tile)) : GetBayRoadStopDir(tile), bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							ret = Command<Commands::LandscapeClear>::Do(flags, tile);
							if (ret.Failed()) return ret;
						}
						break;
					}

					case StationType::Buoy:
						/* Buoys are always allowed */
						break;

					case StationType::Dock: {
						CommandCost ret = IsDockBridgeAboveOK(tile, bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							ret = Command<Commands::LandscapeClear>::Do(flags, tile);
							if (ret.Failed()) return ret;
						}
						break;
					}

					default: {
						CommandCost ret = Command<Commands::LandscapeClear>::Do(flags, tile);
						if (ret.Failed()) return ret;
						break;
					}
				}
			}

			if (IsTileType(tile, TileType::Water) && IsLock(tile)) {
				CommandCost ret = IsLockBridgeAboveOK(tile, (LockPart)GetLockPart(tile), GetLockDirection(tile), bridge_above);
				if (ret.Failed()) {
					if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
					ret = Command<Commands::LandscapeClear>::Do(flags, tile);
					if (ret.Failed()) return ret;
				}
			}

			if (IsRailDepotTile(tile) || IsRoadDepotTile(tile) || IsShipDepotTile(tile)) {
				CommandCost ret = IsExistingDepotBridgeAboveOK(tile, bridge_above);
				if (ret.Failed()) {
					if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
					ret = Command<Commands::LandscapeClear>::Do(flags, tile);
					if (ret.Failed()) return ret;
				}
			}
		}

		is_upgrade = true;
	} else {
		/* Build a new bridge. */

		bool allow_on_slopes = (_settings_game.construction.build_on_slopes && transport_type != TransportType::Water);

		/* Try and clear the start landscape */
		CommandCost ret = Command<Commands::LandscapeClear>::Do(flags, tile_start);
		if (ret.Failed()) return ret;
		cost = ret;

		if (terraform_cost_north.Failed() || (terraform_cost_north.GetCost() != 0 && !allow_on_slopes)) return CommandCost(STR_ERROR_LAND_SLOPED_IN_WRONG_DIRECTION);
		cost.AddCost(terraform_cost_north.GetCost());

		/* Try and clear the end landscape */
		ret = Command<Commands::LandscapeClear>::Do(flags, tile_end);
		if (ret.Failed()) return ret;
		cost.AddCost(ret.GetCost());

		/* false - end tile slope check */
		if (terraform_cost_south.Failed() || (terraform_cost_south.GetCost() != 0 && !allow_on_slopes)) return CommandCost(STR_ERROR_LAND_SLOPED_IN_WRONG_DIRECTION);
		cost.AddCost(terraform_cost_south.GetCost());

		/* Check for bridges above the bridge ramps. */
		for (TileIndex tile : {tile_start, tile_end}) {
			if (!IsBridgeAbove(tile)) continue;

			if (direction == GetBridgeAxis(tile)) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);

			if (z_start + 1 == GetBridgeHeight(GetNorthernBridgeEnd(tile))) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
		}

		TileIndexDiff delta = TileOffsByAxis(direction);
		for (TileIndex tile = tile_start + delta; tile != tile_end; tile += delta) {
			if (GetTileMaxZ(tile) > z_start) return CommandCost(STR_ERROR_BRIDGE_TOO_LOW_FOR_TERRAIN);

			if (z_start >= (GetTileZ(tile) + _settings_game.construction.max_bridge_height)) {
				/*
				 * Disallow too high bridges.
				 * Properly rendering a map where very high bridges (might) exist is expensive.
				 * See http://www.tt-forums.net/viewtopic.php?f=33&t=40844&start=980#p1131762
				 * for a detailed discussion. z_start here is one heightlevel below the bridge level.
				 */
				return CommandCost(STR_ERROR_BRIDGE_TOO_HIGH_FOR_TERRAIN);
			}

			if (IsBridgeAbove(tile)) {
				/* Disallow crossing bridges for the time being */
				return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
			}

			switch (GetTileType(tile)) {
				case TileType::Water:
					if (IsLock(tile)) {
						CommandCost ret = IsLockBridgeAboveOK(tile, (LockPart)GetLockPart(tile), GetLockDirection(tile), bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							goto not_valid_below;
						}
					} else if (IsShipDepot(tile)) {
						CommandCost ret = IsExistingDepotBridgeAboveOK(tile, bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							goto not_valid_below;
						}
					} else if (!IsWater(tile) && !IsCoast(tile)) {
						goto not_valid_below;
					}
					break;

				case TileType::Railway:
					if (IsRailDepot(tile)) {
						CommandCost ret = IsExistingDepotBridgeAboveOK(tile, bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							goto not_valid_below;
						}
					} else if (!IsPlainRail(tile)) {
						goto not_valid_below;
					}
					break;

				case TileType::Road:
					if (IsRoadDepot(tile)) {
						CommandCost ret = IsExistingDepotBridgeAboveOK(tile, bridge_above);
						if (ret.Failed()) {
							if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
							goto not_valid_below;
						}
					}
					break;

				case TileType::TunnelBridge:
					if (IsTunnel(tile)) break;
					if (direction == DiagDirToAxis(GetTunnelBridgeDirection(tile))) goto not_valid_below;
					if (z_start < GetBridgeHeight(tile)) goto not_valid_below;
					break;

				case TileType::Object: {
					if (_settings_game.construction.allow_grf_objects_under_bridges && GetObjectType(tile) >= NEW_OBJECT_OFFSET) break;
					const ObjectSpec *spec = ObjectSpec::GetByTile(tile);
					if (!spec->flags.Test(ObjectFlag::AllowUnderBridge)) goto not_valid_below;

					int height_diff = GetTileMaxZ(tile) + spec->height - z_start;
					if (height_diff > 0) return CommandCostWithParam(STR_ERROR_BRIDGE_TOO_LOW_FOR_OBJECT, height_diff * TILE_HEIGHT_STEP);
					break;
				}

				case TileType::Station: {
					const StationType station_type = GetStationType(tile);
					switch (station_type) {
						case StationType::Airport:
							goto not_valid_below;

						case StationType::Rail:
						case StationType::RailWaypoint: {
							CommandCost ret = IsRailStationBridgeAboveOk(tile, GetStationSpec(tile), station_type, GetStationGfx(tile), bridge_above);
							if (ret.Failed()) {
								if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
								goto not_valid_below;
							}
							break;
						}

						case StationType::Bus:
						case StationType::Truck:
						case StationType::RoadWaypoint: {
							CommandCost ret = IsRoadStopBridgeAboveOK(tile, GetRoadStopSpec(tile), station_type, IsDriveThroughStopTile(tile),
									IsDriveThroughStopTile(tile) ? AxisToDiagDir(GetDriveThroughStopAxis(tile)) : GetBayRoadStopDir(tile), bridge_above);
							if (ret.Failed()) {
								if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
								goto not_valid_below;
							}
							break;
						}

						case StationType::Buoy:
							/* Buoys are always allowed */
							break;

						case StationType::Dock: {
							CommandCost ret = IsDockBridgeAboveOK(tile, bridge_above);
							if (ret.Failed()) {
								if (ret.GetErrorMessage() != INVALID_STRING_ID) return ret;
								goto not_valid_below;
							}
							break;
						}

						default:
							goto not_valid_below;
					}
					break;
				}

				case TileType::Clear:
					break;

				default:
	not_valid_below:;
					/* try and clear the middle landscape */
					ret = Command<Commands::LandscapeClear>::Do(flags, tile);
					if (ret.Failed()) return ret;
					cost.AddCost(ret.GetCost());
					break;
			}

			if (flags.Test(DoCommandFlag::Execute)) {
				/* We do this here because when replacing a bridge with another
				 * type calling SetBridgeMiddle isn't needed. After all, the
				 * tile already has the has_bridge_above bits set. */
				SetBridgeMiddle(tile, direction);
			}
		}

		owner = company;
		is_new_owner = true;
	}

	/* do the drill? */
	if (flags.Test(DoCommandFlag::Execute)) {
		DiagDirection dir = AxisToDiagDir(direction);

		Company *c = Company::GetIfValid(company);
		switch (transport_type) {
			case TransportType::Rail:
				if (is_upgrade) SubtractRailTunnelBridgeInfrastructure(tile_start, tile_end);
				/* Add to company infrastructure count if required. */
				MakeRailBridgeRamp(tile_start, owner, bridge_type, dir,                 railtype, is_upgrade);
				MakeRailBridgeRamp(tile_end,   owner, bridge_type, ReverseDiagDir(dir), railtype, is_upgrade);
				AddRailTunnelBridgeInfrastructure(tile_start, tile_end);
				break;

			case TransportType::Road: {
				if (is_upgrade) SubtractRoadTunnelBridgeInfrastructure(tile_start, tile_end);
				auto make_bridge_ramp = [company, owner, is_upgrade, is_new_owner, bridge_type, roadtype](TileIndex t, DiagDirection d) {
					RoadType road_rt = is_upgrade ? GetRoadTypeRoad(t) : INVALID_ROADTYPE;
					RoadType tram_rt = is_upgrade ? GetRoadTypeTram(t) : INVALID_ROADTYPE;
					bool hasroad = road_rt != INVALID_ROADTYPE;
					bool hastram = tram_rt != INVALID_ROADTYPE;
					if (RoadTypeIsRoad(roadtype)) road_rt = roadtype;
					if (RoadTypeIsTram(roadtype)) tram_rt = roadtype;
					if (is_new_owner) {
						/* Also give unowned present roadtypes to new owner */
						if (hasroad && GetRoadOwner(t, RoadTramType::Road) == OWNER_NONE) hasroad = false;
						if (hastram && GetRoadOwner(t, RoadTramType::Tram) == OWNER_NONE) hastram = false;
					}

					Owner owner_road = hasroad ? GetRoadOwner(t, RoadTramType::Road) : company;
					Owner owner_tram = hastram ? GetRoadOwner(t, RoadTramType::Tram) : company;

					if (is_upgrade) {
						RoadBits road_bits = GetCustomBridgeHeadRoadBits(t, RoadTramType::Road);
						RoadBits tram_bits = GetCustomBridgeHeadRoadBits(t, RoadTramType::Tram);
						MakeRoadBridgeRamp(t, owner, owner_road, owner_tram, bridge_type, d, road_rt, tram_rt);
						auto add_road_bits = [roadtype, d, t](RoadTramType rtt, RoadBits bits, RoadType build_rt) {
							if (GetRoadTramType(roadtype) == rtt) {
								bits |= DiagDirToRoadBits(d);
								if (HasAtMostOneBit(bits)) bits |= DiagDirToRoadBits(ReverseDiagDir(d));
							}
							if (build_rt != INVALID_ROADTYPE) SetCustomBridgeHeadRoadBits(t, rtt, bits);
						};
						add_road_bits(RoadTramType::Road, road_bits, road_rt);
						add_road_bits(RoadTramType::Tram, tram_bits, tram_rt);
					} else {
						MakeRoadBridgeRamp(t, owner, owner_road, owner_tram, bridge_type, d, road_rt, tram_rt);
					}
				};
				make_bridge_ramp(tile_start, dir);
				make_bridge_ramp(tile_end, ReverseDiagDir(dir));
				AddRoadTunnelBridgeInfrastructure(tile_start, tile_end);
				if (RoadLayoutChangeNotificationEnabled(true)) {
					if (IsRoadCustomBridgeHead(tile_start) || IsRoadCustomBridgeHead(tile_end)) {
						NotifyRoadLayoutChanged();
					} else {
						NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(tile_start, tile_end, dir, GetRoadTramType(roadtype));
					}
				}
				UpdateRoadCachedOneWayStatesAroundTile(tile_start);
				UpdateRoadCachedOneWayStatesAroundTile(tile_end);
				break;
			}

			case TransportType::Water:
				if (is_new_owner && c != nullptr) c->infrastructure.water += bridge_len * TUNNELBRIDGE_TRACKBIT_FACTOR;
				MakeAqueductBridgeRamp(tile_start, owner, dir);
				MakeAqueductBridgeRamp(tile_end,   owner, ReverseDiagDir(dir));
				CheckForDockingTile(tile_start);
				CheckForDockingTile(tile_end);
				InvalidateWaterRegion(tile_start);
				InvalidateWaterRegion(tile_end);
				break;

			default:
				NOT_REACHED();
		}

		/* Mark all tiles dirty */
		MarkBridgeDirty(tile_start, tile_end, AxisToDiagDir(direction), z_start);
		DirtyCompanyInfrastructureWindows(company);
	}

	if (flags.Test(DoCommandFlag::Execute) && transport_type == TransportType::Rail) {
		Track track = AxisToTrack(direction);
		AddSideToSignalBuffer(tile_start, DiagDirection::Invalid, company);
		YapfNotifyTrackLayoutChange(tile_start, track);
		for (uint i = 0; i < vehicles_affected.size(); ++i) {
			TryPathReserve(vehicles_affected[i], true);
		}
	}

	/* Human players that build bridges get a selection to choose from (DoCommandFlag::QueryCost)
	 * It's unnecessary to execute this command every time for every bridge.
	 * So it is done only for humans and cost is computed in bridge_gui.cpp.
	 * For (non-spectated) AI, Towns this has to be of course calculated. */
	Company *c = Company::GetIfValid(company);
	if (!flags.Test(DoCommandFlag::QueryCost) || (c != nullptr && c->is_ai && company != _local_company)) {
		switch (transport_type) {
			case TransportType::Road: {
				cost.AddCost(bridge_len * 2 * RoadBuildCost(roadtype));
				if (is_upgrade && DiagDirToRoadBits(GetTunnelBridgeDirection(tile_start)).Any(GetCustomBridgeHeadRoadBits(tile_start, OtherRoadTramType(GetRoadTramType(roadtype))))) {
					cost.AddCost(bridge_len * 2 * RoadBuildCost(GetRoadType(tile_start, OtherRoadTramType(GetRoadTramType(roadtype)))));
				}
				break;
			}

			case TransportType::Rail: cost.AddCost(bridge_len * RailBuildCost(railtype)); break;
			default: break;
		}

		if (c != nullptr) bridge_len = CalcBridgeLenCostFactor(bridge_len);

		if (transport_type != TransportType::Water) {
			cost.AddCost((int64_t)bridge_len * _price[Price::BuildBridge] * GetBridgeSpec(bridge_type)->price >> 8);
		} else {
			/* Aqueducts use a separate base cost. */
			cost.AddCost((int64_t)bridge_len * _price[Price::BuildAqueduct]);
		}

	}

	return cost;
}

static constexpr int CHUNNEL_MIN_RAMP_LENGTH = 4;
static constexpr int CHUNNEL_MAX_RAMP_LENGTH = 9;

/**
 * Check if the amount of tiles of the chunnel ramp is between allowed limits.
 * @param tile the actual tile.
 * @param ramp ramp_start tile.
 * @param delta the tile offset.
 * @return true if allowed.
 */
static inline bool IsRampBetweenLimits(TileIndex ramp_start, TileIndex tile, TileIndexDiff delta)
{
	constexpr int min_length = CHUNNEL_MIN_RAMP_LENGTH;
	constexpr int max_length = CHUNNEL_MAX_RAMP_LENGTH;
	if (Delta(ramp_start, tile) < abs(delta) * min_length || abs(delta) * max_length < Delta(ramp_start, tile)) {
		/* Add 1 in message to have consistency with cursor count in game. */
		return false;
	}

	return true;
}

static CommandCost GetRampBetweenLimitsError()
{
	CommandCost err(STR_ERROR_CHUNNEL_RAMP);
	err.SetEncodedMessage(GetEncodedString(STR_ERROR_CHUNNEL_RAMP, CHUNNEL_MIN_RAMP_LENGTH - 1, CHUNNEL_MAX_RAMP_LENGTH - 1));
	return err;
}

/**
 * See if chunnel building is possible.
 * All chunnel related issues are tucked away in one procedure
 * @pre   only on z level 0.
 * @param tile start tile of tunnel.
 * @param direction the direction we want to build.
 * @param is_chunnel pointer to set if chunnel is allowed or not.
 * @param sea_tiles pointer for the amount of tiles used to cross a sea.
 * @return an error message or if success the is_chunnel flag is set to true and the amount of tiles needed to cross the water is returned.
 */
static inline CommandCost CanBuildChunnel(TileIndex tile, DiagDirection direction, bool &is_chunnel, int &sea_tiles)
{
	const int start_z = 0;
	bool crossed_sea = false;
	TileIndex ramp_start = tile;

	if (GetTileZ(tile) > 0) return CommandCost(STR_ERROR_CHUNNEL_ONLY_OVER_SEA);

	const TileIndexDiff delta = TileOffsByDiagDir(direction);
	for (;;) {
		tile += delta;
		if (!IsValidTile(tile)) return CommandCost(STR_ERROR_CHUNNEL_THROUGH_MAP_BORDER);
		_build_tunnel_endtile = tile;
		Slope end_tileh;
		int end_z;
		std::tie(end_tileh, end_z) = GetTileSlopeZ(tile);

		if (start_z == end_z) {

			/* Handle chunnels only on sea level and only one time crossing. */
			if (!crossed_sea &&
					(IsCoastTile(tile) ||
					(IsValidTile(tile + delta) && HasTileWaterGround(tile + delta)) ||
					(IsValidTile(tile + delta * 2) && HasTileWaterGround(tile + delta * 2)))) {

				/* A shore was found, check if start ramp was too short or too long. */
				if (!IsRampBetweenLimits(ramp_start, tile, delta)) {
					return GetRampBetweenLimitsError();
				}

				/* Pass the water and find a proper shore tile that potentially
				 * could have a tunnel portal behind. */
				for (;;) {
					if (direction == DiagDirection::NE && (end_tileh & SLOPE_NE) == SLOPE_NE) break;
					if (direction == DiagDirection::SE && (end_tileh & SLOPE_SE) == SLOPE_SE) break;
					if (direction == DiagDirection::SW && (end_tileh & SLOPE_SW) == SLOPE_SW) break;
					if (direction == DiagDirection::NW && (end_tileh & SLOPE_NW) == SLOPE_NW) break;

					/* No drilling under oil rigs.*/
					if ((IsTileType(tile, TileType::Station) && IsOilRig(tile)) ||
							(IsTileType(tile, TileType::Industry)               &&
							GetIndustryGfx(tile) >= GFX_OILRIG_1         &&
							GetIndustryGfx(tile) <= GFX_OILRIG_5)) return CommandCost(STR_ERROR_NO_DRILLING_ABOVE_CHUNNEL);

					if (IsTileType(tile, TileType::Water) && IsSea(tile)) crossed_sea = true;
					if (!_cheats.crossing_tunnels.value && IsTunnelInWay(tile, start_z)) return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);

					tile += delta;
					if (!IsValidTile(tile)) return CommandCost(STR_ERROR_CHUNNEL_THROUGH_MAP_BORDER);
					end_tileh = GetTileSlope(tile);
					_build_tunnel_endtile = tile;
					sea_tiles++;
				}
				if (!crossed_sea) return CommandCost(STR_ERROR_CHUNNEL_ONLY_OVER_SEA);
				ramp_start = tile;
			} else {
				/* Check if end ramp was too short or too long after crossing the sea. */
				if (crossed_sea && !IsRampBetweenLimits(ramp_start, tile, delta)) {
					return GetRampBetweenLimitsError();
				}

				break;
			}
		}
		if (!_cheats.crossing_tunnels.value && IsTunnelInWay(tile, start_z)) return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);
	}
	is_chunnel = crossed_sea;

	return CommandCost();
}

/**
 * Build Tunnel.
 * @param flags type of operation
 * @param start_tile start tile of tunnel
 * @param transport_type transport type
 * @param road_rail_type railtype or roadtype
 * @return the cost of this operation or an error
 */
CommandCost CmdBuildTunnel(DoCommandFlags flags, TileIndex start_tile, TransportType transport_type, uint8_t road_rail_type)
{
	CompanyID company = _current_company;

	RailType railtype = INVALID_RAILTYPE;
	RoadType roadtype = INVALID_ROADTYPE;
	_build_tunnel_endtile = INVALID_TILE;
	switch (transport_type) {
		case TransportType::Rail:
			railtype = (RailType)road_rail_type;
			if (!ValParamRailType(railtype)) return CMD_ERROR;
			break;

		case TransportType::Road:
			roadtype = (RoadType)road_rail_type;
			if (!ValParamRoadType(roadtype)) return CMD_ERROR;
			if (RoadNoTunnels(roadtype)) return CommandCost(STR_ERROR_TUNNEL_DISALLOWED_ROAD);
			break;

		default: return CMD_ERROR;
	}

	if (company == OWNER_DEITY) {
		if (transport_type != TransportType::Road) return CMD_ERROR;
		const Town *town = CalcClosestTownFromTile(start_tile);

		company = OWNER_TOWN;

		/* If we are not within a town, we are not owned by the town */
		if (town == nullptr || DistanceSquare(start_tile, town->xy) > town->cache.squared_town_zone_radius[to_underlying(HouseZone::TownEdge)]) {
			company = OWNER_NONE;
		}
	}

	auto [start_tileh, start_z] = GetTileSlopeZ(start_tile);
	DiagDirection direction = GetInclinedSlopeDirection(start_tileh);
	if (direction == DiagDirection::Invalid) return CommandCost(STR_ERROR_SITE_UNSUITABLE_FOR_TUNNEL);

	if (HasTileWaterGround(start_tile)) return CommandCost(STR_ERROR_CAN_T_BUILD_ON_WATER);

	CommandCost ret = Command<Commands::LandscapeClear>::Do(flags, start_tile);
	if (ret.Failed()) return ret;

	/* XXX - do NOT change 'ret' in the loop, as it is used as the price
	 * for the clearing of the entrance of the tunnel. Assigning it to
	 * cost before the loop will yield different costs depending on start-
	 * position, because of increased-cost-by-length: 'cost += cost >> 3' */

	TileIndexDiff delta = TileOffsByDiagDir(direction);

	TileIndex end_tile = start_tile;

	/* Tile shift coefficient. Will decrease for very long tunnels to avoid exponential growth of price*/
	int tiles_coef = 3;
	/* Number of tiles from start of tunnel */
	int tiles = 0;
	/* Number of tiles at which the cost increase coefficient per tile is halved */
	int tiles_bump = 25;
	/* flags for chunnels. */
	bool is_chunnel = false;
	bool crossed_sea = false;
	/* Number of tiles counted for crossing sea */
	int sea_tiles = 0;

	if (start_z == 0 && _settings_game.construction.chunnel) {
		CommandCost chunnel_test = CanBuildChunnel(start_tile, direction, is_chunnel, sea_tiles);
		if (chunnel_test.Failed()) return chunnel_test;
	}

	Slope end_tileh;
	int end_z;
	for (;;) {
		end_tile += delta;
		if (!IsValidTile(end_tile)) return CommandCost(STR_ERROR_TUNNEL_THROUGH_MAP_BORDER);
		std::tie(end_tileh, end_z) = GetTileSlopeZ(end_tile);

		if (start_z == end_z) {
			if (is_chunnel && !crossed_sea){
				end_tile += sea_tiles * delta;
				tiles += sea_tiles;
				crossed_sea = true;
			} else {
				break;
			}
		}
		if (!_cheats.crossing_tunnels.value && IsTunnelInWay(end_tile, start_z)) {
			_build_tunnel_endtile = end_tile;
			return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);
		}
		tiles++;
	}
	/* The cost of the digging. */
	CommandCost cost(ExpensesType::Construction);
	for (int i = 1; i <= tiles; i++) {
		if (i == tiles_bump) {
			tiles_coef++;
			tiles_bump *= 2;
		}

		cost.AddCost(_price[Price::BuildTunnel]);
		cost.AddCost(cost.GetCost() >> tiles_coef); // add a multiplier for longer tunnels
	}

	/* Add the cost of the entrance */
	cost.AddCost(_price[Price::BuildTunnel]);
	cost.AddCost(ret.GetCost());

	/* if the command fails from here on we want the end tile to be highlighted */
	_build_tunnel_endtile = end_tile;

	if (tiles > _settings_game.construction.max_tunnel_length) return CommandCost(STR_ERROR_TUNNEL_TOO_LONG);

	if (HasTileWaterGround(end_tile)) return CommandCost(STR_ERROR_CAN_T_BUILD_ON_WATER);

	/* Clear the tile in any case */
	ret = Command<Commands::LandscapeClear>::Do(flags, end_tile);
	if (ret.Failed()) return CommandCost(STR_ERROR_UNABLE_TO_EXCAVATE_LAND);
	cost.AddCost(ret.GetCost());

	/* slope of end tile must be complementary to the slope of the start tile */
	if (end_tileh != ComplementSlope(start_tileh)) {
		/* Mark the tile as already cleared for the terraform command.
		 * Do this for all tiles (like trees), not only objects. */
		ClearedObjectArea *coa = FindClearedObject(end_tile);
		if (coa == nullptr) {
			coa = &_cleared_object_areas.emplace_back(end_tile, TileArea(end_tile, 1, 1));
		}

		/* Hide the tile from the terraforming command */
		TileIndex old_first_tile = coa->first_tile;
		coa->first_tile = INVALID_TILE;

		/* Commands::TerraformLand may append further items to _cleared_object_areas,
		 * however it will never erase or re-order existing items.
		 * _cleared_object_areas is a value-type self-resizing vector, therefore appending items
		 * may result in a backing-store re-allocation, which would invalidate the coa pointer.
		 * The index of the coa pointer into the _cleared_object_areas vector remains valid,
		 * and can be used safely after the Commands::TerraformLand operation.
		 * Deliberately clear the coa pointer to avoid leaving dangling pointers which could
		 * inadvertently be dereferenced.
		 */
		ClearedObjectArea *begin = _cleared_object_areas.data();
		assert(coa >= begin && coa < begin + _cleared_object_areas.size());
		size_t coa_index = coa - begin;
		assert(coa_index < UINT_MAX); // more than 2**32 cleared areas would be a bug in itself
		coa = nullptr;

		ret = Command<Commands::TerraformLand>::Do(flags, end_tile, end_tileh & start_tileh, false);
		_cleared_object_areas[(uint)coa_index].first_tile = old_first_tile;
		if (ret.Failed()) return CommandCost(STR_ERROR_UNABLE_TO_EXCAVATE_LAND);
		cost.AddCost(ret.GetCost());
	}
	cost.AddCost(_price[Price::BuildTunnel]);

	/* Pay for the rail/road in the tunnel including entrances */
	switch (transport_type) {
		case TransportType::Road: cost.AddCost((tiles + 2) * RoadBuildCost(roadtype) * 2); break;
		case TransportType::Rail: cost.AddCost((tiles + 2) * RailBuildCost(railtype)); break;
		default: NOT_REACHED();
	}

	if (is_chunnel) cost.MultiplyCost(2);

	if (flags.Test(DoCommandFlag::Execute)) {
		Company *c = Company::GetIfValid(company);
		uint num_pieces = (tiles + 2) * TUNNELBRIDGE_TRACKBIT_FACTOR;

		/* The most northern tile first. */
		TileIndex tn = start_tile;
		TileIndex ts = end_tile;
		if(start_tile > end_tile) std::swap(tn, ts);

		if (!Tunnel::CanAllocateItem()) return CommandCost(STR_ERROR_TUNNEL_TOO_MANY);
		const int height = TileHeight(tn);
		const Tunnel *t = Tunnel::Create(tn, ts, height, is_chunnel);
		ViewportMapStoreTunnel(tn, ts, height, true);

		if (transport_type == TransportType::Rail) {
			if (!IsTunnelTile(start_tile) && c != nullptr) c->infrastructure.rail[railtype] += num_pieces;
			MakeRailTunnel(start_tile, company, t->index, direction,                 railtype);
			MakeRailTunnel(end_tile,   company, t->index, ReverseDiagDir(direction), railtype);
			AddSideToSignalBuffer(start_tile, DiagDirection::Invalid, company);
			YapfNotifyTrackLayoutChange(start_tile, DiagDirToDiagTrack(direction));
		} else {
			if (c != nullptr) c->infrastructure.road[roadtype] += num_pieces * 2; // A full diagonal road has two road bits.
			if (RoadLayoutChangeNotificationEnabled(true)) NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(start_tile, end_tile, direction, GetRoadTramType(roadtype));
			RoadType road_rt = RoadTypeIsRoad(roadtype) ? roadtype : INVALID_ROADTYPE;
			RoadType tram_rt = RoadTypeIsTram(roadtype) ? roadtype : INVALID_ROADTYPE;
			MakeRoadTunnel(start_tile, company, t->index, direction,                 road_rt, tram_rt);
			MakeRoadTunnel(end_tile,   company, t->index, ReverseDiagDir(direction), road_rt, tram_rt);
			UpdateRoadCachedOneWayStatesAroundTile(start_tile);
			UpdateRoadCachedOneWayStatesAroundTile(end_tile);
		}
		DirtyCompanyInfrastructureWindows(company);
	}

	return cost;
}


/**
 * Are we allowed to remove the tunnel or bridge at \a tile?
 * @param tile End point of the tunnel or bridge.
 * @return A succeeded command if the tunnel or bridge may be removed, a failed command otherwise.
 */
static inline CommandCost CheckAllowRemoveTunnelBridge(TileIndex tile)
{
	/* Floods can remove anything as well as the scenario editor */
	if (_current_company == OWNER_WATER || _game_mode == GameMode::Editor) return CommandCost();

	switch (GetTunnelBridgeTransportType(tile)) {
		case TransportType::Road: {
			RoadType road_rt = GetRoadTypeRoad(tile);
			RoadType tram_rt = GetRoadTypeTram(tile);
			Owner road_owner = _current_company;
			Owner tram_owner = _current_company;

			if (road_rt != INVALID_ROADTYPE) road_owner = GetRoadOwner(tile, RoadTramType::Road);
			if (tram_rt != INVALID_ROADTYPE) tram_owner = GetRoadOwner(tile, RoadTramType::Tram);

			/* We can remove unowned road and if the town allows it */
			if (road_owner == OWNER_TOWN && _current_company != OWNER_TOWN && !(_settings_game.construction.extra_dynamite || _cheats.magic_bulldozer.value)) {
				/* Town does not allow */
				return CheckTileOwnership(tile);
			}
			if (road_owner == OWNER_NONE || road_owner == OWNER_TOWN) road_owner = _current_company;
			if (tram_owner == OWNER_NONE) tram_owner = _current_company;

			CommandCost ret = CheckOwnership(road_owner, tile);
			if (ret.Succeeded()) ret = CheckOwnership(tram_owner, tile);
			return ret;
		}

		case TransportType::Rail:
			return CheckOwnership(GetTileOwner(tile));

		case TransportType::Water: {
			/* Always allow to remove aqueducts without owner. */
			Owner aqueduct_owner = GetTileOwner(tile);
			if (aqueduct_owner == OWNER_NONE) aqueduct_owner = _current_company;
			return CheckOwnership(aqueduct_owner);
		}

		default: NOT_REACHED();
	}
}

/**
 * Remove a tunnel from the game, update town rating, etc.
 * @param tile Tile containing one of the endpoints of the tunnel.
 * @param flags Command flags.
 * @return Succeeded or failed command.
 */
static CommandCost DoClearTunnel(TileIndex tile, DoCommandFlags flags)
{
	CommandCost ret = CheckAllowRemoveTunnelBridge(tile);
	if (ret.Failed()) return ret;

	const Axis axis = DiagDirToAxis(GetTunnelBridgeDirection(tile));
	TileIndex endtile = GetOtherTunnelEnd(tile);

	ret = TunnelBridgeIsFree(tile, endtile);
	if (ret.Failed()) return ret;

	_build_tunnel_endtile = endtile;

	Town *t = nullptr;
	if (IsTileOwner(tile, OWNER_TOWN) && _game_mode != GameMode::Editor) {
		t = ClosestTownFromTile(tile, UINT_MAX); // town penalty rating

		/* Check if you are allowed to remove the tunnel owned by a town
		 * Removal depends on difficulty settings */
		ret = CheckforTownRating(flags, t, TownRatingCheckType::TunnelBridgeRemove);
		if (ret.Failed()) return ret;
	}

	if (GetTunnelBridgeTransportType(tile) == TransportType::Rail && _settings_game.vehicle.train_braking_model == TBM_REALISTIC) {
		DiagDirection dir = GetTunnelBridgeDirection(tile);
		Track track = DiagDirToDiagTrack(dir);
		if (HasTunnelReservation(tile)) {
			CommandCost ret = CheckTrainReservationPreventsTrackModification(tile, track);
			if (ret.Failed()) return ret;
		}
		if (HasTunnelReservation(endtile)) {
			ret = CheckTrainReservationPreventsTrackModification(endtile, track);
			if (ret.Failed()) return ret;
		}
	}

	/* checks if the owner is town then decrease town rating by RATING_TUNNEL_BRIDGE_DOWN_STEP until
	 * you have a "Poor" (0) town rating */
	if (IsTileOwner(tile, OWNER_TOWN) && _game_mode != GameMode::Editor) {
		ChangeTownRating(t, RATING_TUNNEL_BRIDGE_DOWN_STEP, RATING_TUNNEL_BRIDGE_MINIMUM, flags);
	}

	const bool is_chunnel = Tunnel::GetByTile(tile)->is_chunnel;

	Money base_cost = TunnelBridgeClearCost(tile, Price::ClearTunnel);
	uint len = GetTunnelBridgeLength(tile, endtile) + 2; // Don't forget the end tiles.

	if (flags.Test(DoCommandFlag::Execute)) {
		if (GetTunnelBridgeTransportType(tile) == TransportType::Rail) {
			/* We first need to request values before calling DoClearSquare */
			DiagDirection dir = GetTunnelBridgeDirection(tile);
			Track track = DiagDirToDiagTrack(dir);
			Owner owner = GetTileOwner(tile);

			std::vector<Train *> vehicles_affected;
			auto check_tile = [&](TileIndex t) {
				if (HasTunnelReservation(t)) {
					Train *v = GetTrainForReservation(t, track);
					if (v != nullptr) {
						FreeTrainTrackReservation(v);
						vehicles_affected.push_back(v);
					}
				}
			};
			check_tile(tile);
			check_tile(endtile);

			if (Company::IsValidID(owner)) {
				Company *c = Company::Get(owner);
				c->infrastructure.rail[GetRailType(tile)] -= len * TUNNELBRIDGE_TRACKBIT_FACTOR;
				if (IsTunnelBridgeWithSignalSimulation(tile)) { // handle tunnel/bridge signals.
					c->infrastructure.signal -= GetTunnelBridgeSignalSimulationSignalCount(tile, endtile);
					TraceRestrictNotifySignalRemoval(tile, track);
					TraceRestrictNotifySignalRemoval(endtile, track);
				}
				DirtyCompanyInfrastructureWindows(owner);
			}

			delete Tunnel::GetByTile(tile);

			DoClearSquare(tile);
			DoClearSquare(endtile);

			/* cannot use DiagDirection::Invalid for signal update because the tunnel doesn't exist anymore */
			AddSideToSignalBuffer(tile,    ReverseDiagDir(dir), owner);
			AddSideToSignalBuffer(endtile, dir,                 owner);

			YapfNotifyTrackLayoutChange(tile,    track);
			YapfNotifyTrackLayoutChange(endtile, track);

			for (Train *v : vehicles_affected) {
				TryPathReserve(v);
			}
		} else {
			/* A full diagonal road tile has two road bits. */
			UpdateCompanyRoadInfrastructure(GetRoadTypeRoad(tile), GetRoadOwner(tile, RoadTramType::Road), -(int)(len * 2 * TUNNELBRIDGE_TRACKBIT_FACTOR));
			UpdateCompanyRoadInfrastructure(GetRoadTypeTram(tile), GetRoadOwner(tile, RoadTramType::Tram), -(int)(len * 2 * TUNNELBRIDGE_TRACKBIT_FACTOR));
			if (RoadLayoutChangeNotificationEnabled(false)) {
				NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(tile, endtile, GetTunnelBridgeDirection(tile), RoadTramType::Road);
				NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(tile, endtile, GetTunnelBridgeDirection(tile), RoadTramType::Tram);
			}

			delete Tunnel::GetByTile(tile);

			DoClearSquare(tile);
			DoClearSquare(endtile);

			UpdateRoadCachedOneWayStatesAroundTile(tile);
			UpdateRoadCachedOneWayStatesAroundTile(endtile);
		}
		ViewportMapInvalidateTunnelCacheByTile(tile < endtile ? tile : endtile, axis);
	}

	return CommandCost(ExpensesType::Construction, len * base_cost * (is_chunnel ? 2 : 1));
}


/**
 * Remove a bridge from the game, update town rating, etc.
 * @param tile Tile containing one of the endpoints of the bridge.
 * @param flags Command flags.
 * @return Succeeded or failed command.
 */
static CommandCost DoClearBridge(TileIndex tile, DoCommandFlags flags)
{
	CommandCost ret = CheckAllowRemoveTunnelBridge(tile);
	if (ret.Failed()) return ret;

	TileIndex endtile = GetOtherBridgeEnd(tile);

	ret = TunnelBridgeIsFree(tile, endtile);
	if (ret.Failed()) return ret;

	DiagDirection direction = GetTunnelBridgeDirection(tile);
	TileIndexDiff delta = TileOffsByDiagDir(direction);

	Town *t = nullptr;
	if (IsTileOwner(tile, OWNER_TOWN) && _game_mode != GameMode::Editor) {
		t = ClosestTownFromTile(tile, UINT_MAX); // town penalty rating

		/* Check if you are allowed to remove the bridge owned by a town
		 * Removal depends on difficulty settings */
		ret = CheckforTownRating(flags, t, TownRatingCheckType::TunnelBridgeRemove);
		if (ret.Failed()) return ret;
	}

	/* checks if the owner is town then decrease town rating by RATING_TUNNEL_BRIDGE_DOWN_STEP until
	 * you have a "Poor" (0) town rating */
	if (IsTileOwner(tile, OWNER_TOWN) && _game_mode != GameMode::Editor) {
		ChangeTownRating(t, RATING_TUNNEL_BRIDGE_DOWN_STEP, RATING_TUNNEL_BRIDGE_MINIMUM, flags);
	}

	CommandCost cost(ExpensesType::Construction);

	const bool rail = GetTunnelBridgeTransportType(tile) == TransportType::Rail;
	TrackBits tile_tracks = TRACK_BIT_NONE;
	TrackBits endtile_tracks = TRACK_BIT_NONE;
	if (rail) {
		tile_tracks = GetCustomBridgeHeadTrackBits(tile);
		endtile_tracks = GetCustomBridgeHeadTrackBits(endtile);
		cost.AddCost(RailClearCost(GetRailType(tile)) * (CountBits(GetPrimaryTunnelBridgeTrackBits(tile)) + CountBits(GetPrimaryTunnelBridgeTrackBits(endtile)) - 2));
		for (TileIndex t : { tile, endtile }) {
			if (GetSecondaryTunnelBridgeTrackBits(t)) cost.AddCost(RailClearCost(GetSecondaryRailType(t)));
			if (_settings_game.vehicle.train_braking_model == TBM_REALISTIC) {
				TrackBits reserved = GetBridgeReservationTrackBits(t);
				Track track;
				while ((track = RemoveFirstTrack(&reserved)) != INVALID_TRACK) {
					CommandCost ret = CheckTrainReservationPreventsTrackModification(t, track);
					if (ret.Failed()) return ret;
				}
			}
		}
	}

	Money base_cost = TunnelBridgeClearCost(tile, Price::ClearBridge);
	uint middle_len = GetTunnelBridgeLength(tile, endtile);
	uint len = middle_len + 2; // Don't forget the end tiles.

	cost.AddCost(len * base_cost);

	if (flags.Test(DoCommandFlag::Execute)) {
		/* read this value before actual removal of bridge */
		Owner owner = GetTileOwner(tile);
		int height = GetBridgeHeight(tile);
		std::vector<Train *> vehicles_affected;

		if (rail) {
			auto find_train_reservations = [&vehicles_affected](TileIndex tile) {
				TrackBits reserved = GetBridgeReservationTrackBits(tile);
				Track track;
				while ((track = RemoveFirstTrack(&reserved)) != INVALID_TRACK) {
					Train *v = GetTrainForReservation(tile, track);
					if (v != nullptr) {
						FreeTrainTrackReservation(v);
						vehicles_affected.push_back(v);
					}
				}
			};
			find_train_reservations(tile);
			find_train_reservations(endtile);
		}

		bool removetile = false;
		bool removeendtile = false;
		bool update_road = false;

		/* Update company infrastructure counts. */
		if (rail) {
			SubtractRailTunnelBridgeInfrastructure(tile, endtile);
			if (IsTunnelBridgeWithSignalSimulation(tile)) {
				TraceRestrictNotifySignalRemoval(tile, FindFirstTrack(GetAcrossTunnelBridgeTrackBits(tile)));
				TraceRestrictNotifySignalRemoval(endtile, FindFirstTrack(GetAcrossTunnelBridgeTrackBits(endtile)));
			}
		} else if (GetTunnelBridgeTransportType(tile) == TransportType::Road) {
			SubtractRoadTunnelBridgeInfrastructure(tile, endtile);
			if (RoadLayoutChangeNotificationEnabled(false)) {
				if (IsRoadCustomBridgeHead(tile) || IsRoadCustomBridgeHead(endtile)) {
					NotifyRoadLayoutChanged();
				} else {
					if (HasRoadTypeRoad(tile)) NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(tile, endtile, direction, RoadTramType::Road);
					if (HasRoadTypeTram(tile)) NotifyRoadLayoutChangedIfSimpleTunnelBridgeNonLeaf(tile, endtile, direction, RoadTramType::Tram);
				}
			}
			update_road = true;
		} else { // Aqueduct
			if (Company::IsValidID(owner)) Company::Get(owner)->infrastructure.water -= len * TUNNELBRIDGE_TRACKBIT_FACTOR;
			removetile    = IsDockingTile(tile);
			removeendtile = IsDockingTile(endtile);
		}
		DirtyAllCompanyInfrastructureWindows();

		if (IsTunnelBridgeWithSignalSimulation(tile)) {
			SetBridgeSignalStyle(tile, 0);
			SetBridgeSignalStyle(endtile, 0);
		}
		if (IsTunnelBridgeSignalSimulationEntrance(tile)) {
			ClearBridgeEntranceSimulatedSignals(tile);
		}
		if (IsTunnelBridgeSignalSimulationEntrance(endtile)) {
			ClearBridgeEntranceSimulatedSignals(endtile);
		}

		DoClearSquare(tile);
		DoClearSquare(endtile);

		if (removetile)    RemoveDockingTile(tile);
		if (removeendtile) RemoveDockingTile(endtile);
		for (TileIndex c = tile + delta; c != endtile; c += delta) {
			/* do not let trees appear from 'nowhere' after removing bridge */
			if (IsNormalRoadTile(c) && GetRoadside(c) == Roadside::Trees) {
				int minz = GetTileMaxZ(c) + 3;
				if (height < minz) SetRoadside(c, Roadside::Paved);
			}
			ClearBridgeMiddle(c);
			MarkTileDirtyByTile(c, VMDF_NOT_MAP_MODE, height - TileHeight(c));
		}

		if (rail) {
			/* cannot use DiagDirection::Invalid for signal update because the bridge doesn't exist anymore */

			auto notify_track_change = [owner](TileIndex tile, DiagDirection direction, TrackBits tracks) {
				auto check_dir = [&](DiagDirection d) {
					if (DiagdirReachesTracks(d) & tracks) AddSideToSignalBuffer(tile, d, owner);
				};
				check_dir(ChangeDiagDir(direction, DiagDirDiff::Right90));
				check_dir(ChangeDiagDir(direction, DiagDirDiff::Reverse));
				check_dir(ChangeDiagDir(direction, DiagDirDiff::Left90));
				YapfNotifyTrackLayoutChange(tile, tracks);
			};
			notify_track_change(tile, direction, tile_tracks);
			notify_track_change(endtile, ReverseDiagDir(direction), endtile_tracks);

			for (uint i = 0; i < vehicles_affected.size(); ++i) {
				TryPathReserve(vehicles_affected[i], true);
			}
		}

		if (update_road) {
			UpdateRoadCachedOneWayStatesAroundTile(tile);
			UpdateRoadCachedOneWayStatesAroundTile(endtile);
		}
	}

	return cost;
}

/** @copydoc ClearTileProc */
static CommandCost ClearTile_TunnelBridge(TileIndex tile, DoCommandFlags flags)
{
	if (IsTunnel(tile)) {
		if (flags.Test(DoCommandFlag::Auto)) return CommandCost(STR_ERROR_MUST_DEMOLISH_TUNNEL_FIRST);
		return DoClearTunnel(tile, flags);
	} else { // IsBridge(tile)
		if (flags.Test(DoCommandFlag::Auto)) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
		return DoClearBridge(tile, flags);
	}
}

/**
 * Draw a single pillar sprite.
 * @param psid      Pillarsprite
 * @param x         Pillar X
 * @param y         Pillar Y
 * @param z         Pillar Z
 * @param w         Bounding box size in X direction
 * @param h         Bounding box size in Y direction
 * @param subsprite Optional subsprite for drawing halfpillars
 */
static inline void DrawPillar(const PalSpriteID &psid, int x, int y, int z, uint8_t w, uint8_t h, const SubSprite *subsprite)
{
	static const int PILLAR_Z_OFFSET = TILE_HEIGHT - BRIDGE_Z_START; ///< Start offset of pillar wrt. bridge (downwards)
	AddSortableSpriteToDraw(psid.sprite, psid.pal, x, y, z, {{0, 0, -PILLAR_Z_OFFSET}, {w, h, BB_HEIGHT_UNDER_BRIDGE}, {0, 0, PILLAR_Z_OFFSET}}, IsTransparencySet(TransparencyOption::Bridges), subsprite);
}

/**
 * Draw two bridge pillars (north and south).
 * @param z_bottom Bottom Z
 * @param z_top    Top Z
 * @param psid     Pillarsprite
 * @param x        Pillar X
 * @param y        Pillar Y
 * @param w        Bounding box size in X direction
 * @param h        Bounding box size in Y direction
 * @return Reached Z at the bottom
 */
static int DrawPillarColumn(int z_bottom, int z_top, const PalSpriteID &psid, int x, int y, int w, int h)
{
	int cur_z;
	for (cur_z = z_top; cur_z >= z_bottom; cur_z -= TILE_HEIGHT) {
		DrawPillar(psid, x, y, cur_z, w, h, nullptr);
	}
	return cur_z;
}

/**
 * Draws the pillars under high bridges.
 *
 * @param psid Image and palette of a bridge pillar.
 * @param ti #TileInfo of current bridge-middle-tile.
 * @param axis Orientation of bridge.
 * @param drawfarpillar Whether to draw the pillar at the back
 * @param x Sprite X position of front pillar.
 * @param y Sprite Y position of front pillar.
 * @param z_bridge Absolute height of bridge bottom.
 */
static void DrawBridgePillars(const PalSpriteID &psid, const TileInfo *ti, Axis axis, bool drawfarpillar, int x, int y, int z_bridge)
{
	static constexpr AxisIndexArray<int> bounding_box_size{16, 2}; ///< bounding box size of pillars along bridge direction
	static constexpr AxisIndexArray<int> back_pillar_offset{0, 9}; ///< sprite position offset of back facing pillar

	static const int INF = 1000; ///< big number compared to sprite size
	static constexpr AxisIndexArray<std::array<SubSprite, 2>> half_pillar_sub_sprite{{{
		{{ {  -14, -INF, INF, INF }, { -INF, -INF, -15, INF } }}, // X axis, north and south
		{{ { -INF, -INF,  15, INF }, {   16, -INF, INF, INF } }}, // Y axis, north and south
	}}};

	if (psid.sprite == 0) return;

	/* Determine ground height under pillars */
	DiagDirection south_dir = AxisToDiagDir(axis);
	auto [z_front_south, z_back_south] = GetSlopePixelZOnEdge(ti->tileh, south_dir, ti->z);
	auto [z_front_north, z_back_north] = GetSlopePixelZOnEdge(ti->tileh, ReverseDiagDir(south_dir), ti->z);

	/* Shared height of pillars */
	int z_front = std::max(z_front_north, z_front_south);
	int z_back = std::max(z_back_north, z_back_south);

	/* x and y size of bounding-box of pillars */
	int w = bounding_box_size[axis];
	int h = bounding_box_size[OtherAxis(axis)];
	/* sprite position of back facing pillar */
	int x_back = x - back_pillar_offset[axis];
	int y_back = y - back_pillar_offset[OtherAxis(axis)];

	/* Draw front pillars */
	int bottom_z = DrawPillarColumn(z_front, z_bridge, psid, x, y, w, h);
	if (z_front_north < z_front) DrawPillar(psid, x, y, bottom_z, w, h, &half_pillar_sub_sprite[axis][0]);
	if (z_front_south < z_front) DrawPillar(psid, x, y, bottom_z, w, h, &half_pillar_sub_sprite[axis][1]);

	/* Draw back pillars, skip top two parts, which are hidden by the bridge */
	int z_bridge_back = z_bridge - 2 * (int)TILE_HEIGHT;
	if (drawfarpillar && (z_back_north <= z_bridge_back || z_back_south <= z_bridge_back)) {
		bottom_z = DrawPillarColumn(z_back, z_bridge_back, psid, x_back, y_back, w, h);
		if (z_back_north < z_back) DrawPillar(psid, x_back, y_back, bottom_z, w, h, &half_pillar_sub_sprite[axis][0]);
		if (z_back_south < z_back) DrawPillar(psid, x_back, y_back, bottom_z, w, h, &half_pillar_sub_sprite[axis][1]);
	}
}

/**
 * Retrieve the sprites required for catenary on a road/tram bridge.
 * @param rti              RoadTypeInfo for the road or tram type to get catenary for
 * @param head_tile        Bridge head tile with roadtype information
 * @param offset           Sprite offset identifying flat to sloped bridge tiles
 * @param head             Are we drawing bridge head?
 * @param[out] spr_back    Back catenary sprite to use
 * @param[out] spr_front   Front catenary sprite to use
 */
static void GetBridgeRoadCatenary(const RoadTypeInfo *rti, TileIndex head_tile, int offset, bool head, SpriteID &spr_back, SpriteID &spr_front)
{
	static const SpriteID back_offsets[6]  = { 95,  96,  99, 102, 100, 101 };
	static const SpriteID front_offsets[6] = { 97,  98, 103, 106, 104, 105 };

	/* Simplified from DrawRoadTypeCatenary() to remove all the special cases required for regular ground road */
	spr_back = GetCustomRoadSprite(rti, head_tile, RoadSpriteType::CatenaryRear, head ? TileContext::Normal : TileContext::OnBridge);
	spr_front = GetCustomRoadSprite(rti, head_tile, RoadSpriteType::CatenaryFront, head ? TileContext::Normal : TileContext::OnBridge);
	if (spr_back == 0 && spr_front == 0) {
		spr_back = SPR_TRAMWAY_BASE + back_offsets[offset];
		spr_front = SPR_TRAMWAY_BASE + front_offsets[offset];
	} else {
		if (spr_back != 0) spr_back += 23 + offset;
		if (spr_front != 0) spr_front += 23 + offset;
	}
}

/**
 * Draws the road and trambits over an already drawn (lower end) of a bridge.
 * @param head_tile    bridge head tile with roadtype information
 * @param x            the x of the bridge
 * @param y            the y of the bridge
 * @param z            the z of the bridge
 * @param offset       sprite offset identifying flat to sloped bridge tiles
 * @param head         are we drawing bridge head?
 * @param is_custom_layout Set if the bridge uses a custom sprite layout.
 */
static void DrawBridgeRoadBits(TileIndex head_tile, int x, int y, int z, int offset, bool head, bool is_custom_layout)
{
	RoadType road_rt = GetRoadTypeRoad(head_tile);
	RoadType tram_rt = GetRoadTypeTram(head_tile);
	if (IsRoadCustomBridgeHeadTile(head_tile)) {
		RoadBits entrance_bit = DiagDirToRoadBits(GetTunnelBridgeDirection(head_tile));
		if (road_rt != INVALID_ROADTYPE && !GetCustomBridgeHeadRoadBits(head_tile, RoadTramType::Road).Any(entrance_bit)) road_rt = INVALID_ROADTYPE;
		if (tram_rt != INVALID_ROADTYPE && !GetCustomBridgeHeadRoadBits(head_tile, RoadTramType::Tram).Any(entrance_bit)) tram_rt = INVALID_ROADTYPE;
	}
	const RoadTypeInfo *road_rti = road_rt == INVALID_ROADTYPE ? nullptr : GetRoadTypeInfo(road_rt);
	const RoadTypeInfo *tram_rti = tram_rt == INVALID_ROADTYPE ? nullptr : GetRoadTypeInfo(tram_rt);

	SpriteID seq_back[5] = { 0 };
	bool trans_back[5] = { false };
	SpriteID seq_front[4] = { 0 };
	bool trans_front[4] = { false };

	static const SpriteID overlay_offsets[6] = {   0,   1,  11,  12,  13,  14 };
	if (head || !IsInvisibilitySet(TransparencyOption::Bridges)) {
		/* Road underlay takes precedence over tram */
		trans_back[0] = !head && IsTransparencySet(TransparencyOption::Bridges);
		if (road_rti != nullptr) {
			if (road_rti->UsesOverlay()) {
				seq_back[0] = GetCustomRoadSprite(road_rti, head_tile, RoadSpriteType::Bridge, head ? TileContext::Normal : TileContext::OnBridge) + offset;
			} else if (is_custom_layout) {
				/* For custom layouts draw a custom bridge deck. */
				seq_back[0] = SPR_BRIDGE_DECKS_ROAD + offset;
			}
		} else if (tram_rti != nullptr) {
			if (tram_rti->UsesOverlay()) {
				seq_back[0] = GetCustomRoadSprite(tram_rti, head_tile, RoadSpriteType::Bridge, head ? TileContext::Normal : TileContext::OnBridge) + offset;
			} else {
				seq_back[0] = SPR_TRAMWAY_BRIDGE + offset;
			}
		}

		/* Draw road overlay */
		trans_back[1] = !head && IsTransparencySet(TransparencyOption::Bridges);
		if (road_rti != nullptr) {
			if (road_rti->UsesOverlay()) {
				seq_back[1] = GetCustomRoadSprite(road_rti, head_tile, RoadSpriteType::Overlay, head ? TileContext::Normal : TileContext::OnBridge);
				if (seq_back[1] != 0) seq_back[1] += overlay_offsets[offset];
			}
		}

		/* Draw tram overlay */
		trans_back[2] = !head && IsTransparencySet(TransparencyOption::Bridges);
		if (tram_rti != nullptr) {
			if (tram_rti->UsesOverlay()) {
				seq_back[2] = GetCustomRoadSprite(tram_rti, head_tile, RoadSpriteType::Overlay, head ? TileContext::Normal : TileContext::OnBridge);
				if (seq_back[2] != 0) seq_back[2] += overlay_offsets[offset];
			} else if (road_rti != nullptr) {
				seq_back[2] = SPR_TRAMWAY_OVERLAY + overlay_offsets[offset];
			}
		}

		/* Both the road and tram catenary sprites need to be on their own layers so they can both be drawn */
		trans_back[3] = IsTransparencySet(TransparencyOption::Catenary);
		trans_back[4] = IsTransparencySet(TransparencyOption::Catenary);
		trans_front[0] = IsTransparencySet(TransparencyOption::Catenary);
		trans_front[1] = IsTransparencySet(TransparencyOption::Catenary);

		if (road_rti != nullptr && HasRoadCatenaryDrawn(road_rt)) {
			GetBridgeRoadCatenary(road_rti, head_tile, offset, head, seq_back[3], seq_front[0]);
		}

		if (tram_rti != nullptr && HasRoadCatenaryDrawn(tram_rt)) {
			GetBridgeRoadCatenary(tram_rti, head_tile, offset, head, seq_back[4], seq_front[1]);
		}
	}

	static constexpr SpriteBounds back_bounds[6] = {
		{{}, {0, TILE_SIZE, 40}, {}},
		{{}, {TILE_SIZE, 0, 40}, {}},
		{{}, {TILE_SIZE, 0, 40}, {}},
		{{}, {0, TILE_SIZE, 40}, {}},
		{{}, {TILE_SIZE, 0, 40}, {}},
		{{}, {0, TILE_SIZE, 40}, {}},
	};

	/* The sprites under the vehicles are drawn as SpriteCombine. StartSpriteCombine() has already been called
	 * The bounding boxes here are the same as for bridge front/roof */
	auto draw_back_sprite = [&](SpriteID spr, bool transparent) {
		if (spr != 0) {
			AddSortableSpriteToDraw(spr, PAL_NONE, x, y, z, back_bounds[offset], transparent);
		}
	};

	/* Draw first 3 back sprites, then any one-way sprite, then remaining back sprites (catenary) */
	for (uint i = 0; i < 3; ++i) {
		draw_back_sprite(seq_back[i], trans_back[i]);
	}
	if (head && road_rti != nullptr) {
		DisallowedRoadDirections drd = GetBridgeDisallowedRoadDirections(head_tile);
		if (drd != DRD_NONE) {
			SpriteID oneway = GetCustomRoadSprite(road_rti, head_tile, RoadSpriteType::Oneway);
			if (oneway == 0) oneway = SPR_ONEWAY_BASE;

			int z_offset = 0;
			if (offset == 2 || offset == 5) {        // SLOPE_NE, SLOPE_NW
				oneway += ONEWAY_SLOPE_N_OFFSET;
				z_offset = TILE_HEIGHT / 2;
			} else if (offset == 3 || offset == 4) { // SLOPE_SE, SLOPE_SW
				oneway += ONEWAY_SLOPE_S_OFFSET;
				z_offset = TILE_HEIGHT / 2;
			}
			static constexpr uint8_t is_x_axis = 0x16;
			AddSortableSpriteToDraw(oneway + drd.base() - 1 + (HasBit(is_x_axis, offset) ? 0 : 3), PAL_NONE,
					x + 8, y + 8, z + z_offset, back_bounds[offset], false);
		}
	}
	for (uint i = 3; i < lengthof(seq_back); ++i) {
		draw_back_sprite(seq_back[i], trans_back[i]);
	}

	/* Start a new SpriteCombine for the front part */
	EndSpriteCombine();
	StartSpriteCombine();

	static constexpr SpriteBounds front_bounds[6] = {
		{{15, 0, 0}, {0, TILE_SIZE, 40}, {-15, 0, 0}},
		{{0, 15, 0}, {TILE_SIZE, 0, 40}, {0, -15, 0}},
		{{0, 15, 0}, {TILE_SIZE, 0, 40}, {0, -15, 0}},
		{{15, 0, 0}, {0, TILE_SIZE, 40}, {-15, 0, 0}},
		{{0, 15, 0}, {TILE_SIZE, 0, 40}, {0, -15, 0}},
		{{15, 0, 0}, {0, TILE_SIZE, 40}, {-15, 0, 0}},
	};

	for (uint i = 0; i < lengthof(seq_front); ++i) {
		if (seq_front[i] != 0) {
			AddSortableSpriteToDraw(seq_front[i], PAL_NONE, x, y, z, front_bounds[offset], trans_front[i]);
		}
	}
}

static void DrawTunnelBridgeRampSingleSignal(const TileInfo *ti, bool is_green, uint position, SignalType type, bool show_exit)
{
	bool side = IsTrainSignalSideRight();
	DiagDirection dir = GetTunnelBridgeDirection(ti->tile);

	uint8_t style = GetTunnelBridgeSignalStyle(ti->tile);
	side ^= HasBit(_signal_style_masks.signal_opposite_side, style);

	static const Point SignalPositions[2][4] = {
		{   /*  X         X         Y         Y     Signals on the left side */
			{13,  3}, { 2, 13}, { 3,  4}, {13, 14}
		}, {/*  X         X         Y         Y     Signals on the right side */
			{14, 13}, { 3,  3}, {13,  2}, { 3, 13}
		}
	};

	uint x = TileX(ti->tile) * TILE_SIZE + SignalPositions[side != show_exit][position ^ (show_exit ? 1 : 0)].x;
	uint y = TileY(ti->tile) * TILE_SIZE + SignalPositions[side != show_exit][position ^ (show_exit ? 1 : 0)].y;
	uint z = ti->z;

	if (ti->tileh == SLOPE_FLAT && side == show_exit && dir == DiagDirection::SE) z += 2;
	if (ti->tileh == SLOPE_FLAT && side != show_exit && dir == DiagDirection::SW) z += 2;

	if (ti->tileh != SLOPE_FLAT && IsBridge(ti->tile)) z += 8; // sloped bridge head
	SignalVariant variant = IsTunnelBridgeSemaphore(ti->tile) ? SignalVariant::Semaphore : SignalVariant::Electric;
	const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(ti->tile));

	uint8_t aspect = 0;
	if (is_green) {
		if (_extra_aspects > 0) {
			aspect = show_exit ? GetTunnelBridgeExitSignalAspect(ti->tile) : GetTunnelBridgeEntranceSignalAspect(ti->tile);
		} else {
			aspect = 1;
		}
	}
	bool show_restricted = IsTunnelBridgeRestrictedSignal(ti->tile);
	const TraceRestrictProgram *prog = show_restricted ? GetExistingTraceRestrictProgram(ti->tile, FindFirstTrack(GetAcrossTunnelBridgeTrackBits(ti->tile))) : nullptr;
	CustomSignalSpriteContext ctx = { show_exit ? CSSC_TUNNEL_BRIDGE_EXIT : CSSC_TUNNEL_BRIDGE_ENTRANCE };
	if (IsTunnel(ti->tile)) ctx.ctx_flags |= CSSCF_TUNNEL;
	const CustomSignalSpriteResult result = GetCustomSignalSprite(rti, ti->tile, type, variant, aspect, ctx, style, prog, z);
	PalSpriteID sprite = result.sprite;
	bool is_custom_sprite = (sprite.sprite != 0);

	if (is_custom_sprite) {
		sprite.sprite += position;
	} else {
		if (variant == SignalVariant::Electric && type == SignalType::Block) {
			/* Normal electric signals are picked from original sprites. */
			sprite = { SPR_ORIGINAL_SIGNALS_BASE + ((position << 1) + is_green), PAL_NONE };
			if (_settings_client.gui.show_all_signal_default == SSDM_ON) sprite.sprite += SPR_DUP_ORIGINAL_SIGNALS_BASE - SPR_ORIGINAL_SIGNALS_BASE;
		} else {
			/* All other signals are picked from add on sprites. */
			sprite = { SPR_SIGNALS_BASE + ((to_underlying(type) - 1) * 16 + to_underlying(variant) * 64 + (position << 1) + is_green) + (IsSignalSpritePBS(type) ? 64 : 0), PAL_NONE };
			if (_settings_client.gui.show_all_signal_default == SSDM_ON) sprite.sprite += SPR_DUP_SIGNALS_BASE - SPR_SIGNALS_BASE;
		}
		SpriteFile *file = GetOriginFile(sprite.sprite);
		is_custom_sprite = (file != nullptr) && (file->flags & SFF_USERGRF);
	}

	if (is_custom_sprite && show_restricted && style == 0 && _settings_client.gui.show_restricted_signal_recolour &&
			_settings_client.gui.show_all_signal_default == SSDM_RESTRICTED_RECOLOUR && !result.restricted_valid && variant == SignalVariant::Electric) {
		/* Use duplicate sprite block, instead of GRF-specified signals */
		sprite = { (type == SignalType::Block && variant == SignalVariant::Electric) ? SPR_DUP_ORIGINAL_SIGNALS_BASE : SPR_DUP_SIGNALS_BASE - 16, PAL_NONE };
		sprite.sprite += to_underlying(type) * 16 + to_underlying(variant) * 64 + position * 2 + is_green + (IsSignalSpritePBS(type) ? 64 : 0);
		is_custom_sprite = false;
	}

	if (!is_custom_sprite && show_restricted && variant == SignalVariant::Electric && _settings_client.gui.show_restricted_signal_recolour) {
		extern void DrawRestrictedSignal(SignalType type, SpriteID sprite, int x, int y, int z, uint8_t dz, int8_t bb_offset_z);
		DrawRestrictedSignal(type, sprite.sprite, x, y, z, TILE_HEIGHT, BB_Z_SEPARATOR);
	} else {
		AddSortableSpriteToDraw(sprite.sprite, sprite.pal, x, y, z, {{0, 0, BB_Z_SEPARATOR}, {1, 1, TILE_HEIGHT}, {0, 0, -BB_Z_SEPARATOR}});
	}
}

SignalType GetTunnelBridgeDisplaySignalType(TileIndex tile)
{
	SignalType sig_type = SignalType::Block;
	if (IsTunnelBridgeSignalSimulationBidirectional(tile)) {
		sig_type = SignalType::Path;
	} else if (IsTunnelBridgePBS(tile)) {
		sig_type = SignalType::PathOneWay;
	}
	return sig_type;
}

/* Draws a signal on tunnel / bridge entrance tile. */
static void DrawTunnelBridgeRampSignal(const TileInfo *ti)
{
	DiagDirection dir = GetTunnelBridgeDirection(ti->tile);

	uint position;
	switch (dir) {
		default: NOT_REACHED();
		case DiagDirection::NE: position = 0; break;
		case DiagDirection::SE: position = 2; break;
		case DiagDirection::SW: position = 1; break;
		case DiagDirection::NW: position = 3; break;
	}

	if (IsTunnelBridgeSignalSimulationExit(ti->tile)) {
		DrawTunnelBridgeRampSingleSignal(ti, (GetTunnelBridgeExitSignalState(ti->tile) == SignalState::Green), position ^ 1, GetTunnelBridgeDisplaySignalType(ti->tile), true);
	}
	if (IsTunnelBridgeSignalSimulationEntrance(ti->tile)) {
		SignalState state = GetTunnelBridgeEntranceSignalState(ti->tile);
		if (state == SignalState::Green && IsTunnelBridgeSignalSimulationBidirectional(ti->tile) && _settings_game.vehicle.train_braking_model == TBM_REALISTIC) {
			/* Bidirectional tunnel/bridge in realistic braking mode: display green entrance signals as visually red
			 * when entrance is not reserved, or exit signal is green. */
			if (!HasAcrossTunnelBridgeReservation(ti->tile) || GetTunnelBridgeExitSignalState(ti->tile) == SignalState::Green) {
				state = SignalState::Red;
			}
		}
		DrawTunnelBridgeRampSingleSignal(ti, (state == SignalState::Green), position, GetTunnelBridgeDisplaySignalType(ti->tile), false);
	}
}

static void GetBridgeSignalXY(TileIndex tile, DiagDirection bridge_direction, bool opposite_side, uint &position, uint &x, uint &y)
{
	bool side = IsTrainSignalSideRight() ^ opposite_side;

	static const Point SignalPositions[2][4] = {
		{   /*  X         X         Y         Y     Signals on the left side */
			{11,  3}, { 4, 13}, { 3,  4}, {11, 13}
		}, {/*  X         X         Y         Y     Signals on the right side */
			{11, 13}, { 4,  3}, {13,  4}, { 3, 11}
		}
	};

	switch (bridge_direction) {
		default: NOT_REACHED();
		case DiagDirection::NE: position = 0; break;
		case DiagDirection::SE: position = 2; break;
		case DiagDirection::SW: position = 1; break;
		case DiagDirection::NW: position = 3; break;
	}

	x = TileX(tile) * TILE_SIZE + SignalPositions[side][position].x;
	y = TileY(tile) * TILE_SIZE + SignalPositions[side][position].y;
}

/* Draws a signal on tunnel / bridge entrance tile. */
static void DrawBridgeSignalOnMiddlePart(const TileInfo *ti, TileIndex bridge_start_tile, TileIndex bridge_end_tile, uint z)
{
	uint bridge_signal_position = 0;
	int m2_position = 0;

	const uint bridge_section = GetTunnelBridgeLength(ti->tile, bridge_start_tile) + 1;
	const uint simulated_wormhole_signals = GetTunnelBridgeSignalSimulationSpacing(bridge_start_tile);

	while (bridge_signal_position <= bridge_section) {
		bridge_signal_position += simulated_wormhole_signals;
		if (bridge_signal_position == bridge_section) {
			uint8_t style = GetBridgeSignalStyle(bridge_start_tile);

			uint position, x, y;
			GetBridgeSignalXY(ti->tile, GetTunnelBridgeDirection(bridge_start_tile), HasBit(_signal_style_masks.signal_opposite_side, style), position, x, y);

			SignalVariant variant = IsTunnelBridgeSemaphore(bridge_start_tile) ? SignalVariant::Semaphore : SignalVariant::Electric;
			SignalState state = GetBridgeEntranceSimulatedSignalState(bridge_start_tile, m2_position);
			if (state == SignalState::Green && IsTunnelBridgeSignalSimulationBidirectional(bridge_start_tile) && _settings_game.vehicle.train_braking_model == TBM_REALISTIC) {
				/* Bidirectional tunnel/bridge in realistic braking mode: display green middle signals as visually red when
				 * other end is reserved in incoming direction, or when both entrance signals are green and the entrance is not reserved. */
				if (HasAcrossTunnelBridgeReservation(bridge_end_tile) &&
						GetTunnelBridgeExitSignalState(bridge_end_tile) != SignalState::Green &&
						GetTunnelBridgeEntranceSignalState(bridge_end_tile) == SignalState::Green) {
					state = SignalState::Red;
				} else if (!HasAcrossTunnelBridgeReservation(bridge_start_tile) &&
						GetTunnelBridgeEntranceSignalState(bridge_start_tile) == SignalState::Green &&
						GetTunnelBridgeEntranceSignalState(bridge_end_tile) == SignalState::Green) {
					state = SignalState::Red;
				}
			}
			uint8_t aspect = 0;
			if (state == SignalState::Green) {
				aspect = 1;
				if (_extra_aspects > 0) {
					const uint bridge_length = GetTunnelBridgeLength(bridge_start_tile, bridge_end_tile) + 1;
					while (true) {
						bridge_signal_position += simulated_wormhole_signals;
						if (bridge_signal_position >= bridge_length) {
							if (GetTunnelBridgeExitSignalState(bridge_end_tile) == SignalState::Green) {
								aspect += GetTunnelBridgeExitSignalAspectForInternalPropagation(bridge_end_tile);
							}
							break;
						}
						m2_position++;
						if (GetBridgeEntranceSimulatedSignalState(bridge_start_tile, m2_position) != SignalState::Green) break;
						aspect++;
						if (aspect >= GetMaximumSignalAspect()) break;
					}
				}
			}

			const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(bridge_start_tile));
			SignalType type = GetTunnelBridgeDisplaySignalType(bridge_start_tile);
			PalSpriteID sprite = GetCustomSignalSprite(rti, bridge_start_tile, type, variant, aspect, { CSSC_BRIDGE_MIDDLE }, style).sprite;

			if (sprite.sprite != 0) {
				sprite.sprite += position;
			} else {
				bool is_green = (state == SignalState::Green);
				if (variant == SignalVariant::Electric && type == SignalType::Block) {
					/* Normal electric signals are picked from original sprites. */
					sprite = { SPR_ORIGINAL_SIGNALS_BASE + ((position << 1) + is_green), PAL_NONE };
					if (_settings_client.gui.show_all_signal_default == SSDM_ON) sprite.sprite += SPR_DUP_ORIGINAL_SIGNALS_BASE - SPR_ORIGINAL_SIGNALS_BASE;
				} else {
					/* All other signals are picked from add on sprites. */
					sprite = { SPR_SIGNALS_BASE + ((to_underlying(type) - 1) * 16 + to_underlying(variant) * 64 + (position << 1) + is_green) + (IsSignalSpritePBS(type) ? 64 : 0), PAL_NONE };
					if (_settings_client.gui.show_all_signal_default == SSDM_ON) sprite.sprite += SPR_DUP_SIGNALS_BASE - SPR_SIGNALS_BASE;
				}
				sprite.pal = PAL_NONE;
			}

			AddSortableSpriteToDraw(sprite.sprite, sprite.pal, x, y, z + 5, {{0, 0, BB_Z_SEPARATOR}, {1, 1, TILE_HEIGHT}, {0, 0, -BB_Z_SEPARATOR}}, IsTransparencySet(TransparencyOption::Bridges) && !_settings_client.gui.always_show_bridge_middle_signals);
			break;
		}
		m2_position++;
	}
}

void MarkSingleBridgeSignalDirty(TileIndex tile, TileIndex bridge_start_tile)
{
	if (_signal_sprite_oversized) {
		MarkTileDirtyByTile(tile, VMDF_NOT_MAP_MODE);
		return;
	}

	bool opposite_side = false;
	if (_signal_style_masks.signal_opposite_side != 0) {
		opposite_side = HasBit(_signal_style_masks.signal_opposite_side, GetTunnelBridgeSignalStyle(bridge_start_tile));
	}

	uint position, x, y;
	GetBridgeSignalXY(tile, GetTunnelBridgeDirection(bridge_start_tile), opposite_side, position, x, y);
	Point pt = RemapCoords(x, y, GetBridgePixelHeight(bridge_start_tile) + 5 - BRIDGE_Z_START);
	MarkAllViewportsDirty(
			pt.x - SIGNAL_DIRTY_LEFT,
			pt.y - SIGNAL_DIRTY_TOP,
			pt.x + SIGNAL_DIRTY_RIGHT,
			pt.y + SIGNAL_DIRTY_BOTTOM,
			VMDF_NOT_MAP_MODE
	);
}

static int GetTunnelBridgeSignalZNonRailCustom(TileIndex tile, bool side, bool exit, DiagDirection dir)
{
	int z;
	if (IsTunnel(tile)) {
		z = GetTileZ(tile) * TILE_HEIGHT;
	} else {
		Slope slope;
		std::tie(slope, z) = GetTilePixelSlope(tile);
		if (slope == SLOPE_FLAT) {
			if (side == exit && dir == DiagDirection::SE) z += 2;
			if (side != exit && dir == DiagDirection::SW) z += 2;
		} else {
			z += 8;
		}
	}

	return z;
}

int GetTunnelBridgeSignalZ(TileIndex tile, bool exit)
{
	if (IsRailCustomBridgeHeadTile(tile)) {
		return GetTileMaxPixelZ(tile);
	}

	bool opposite_side = false;
	if (_signal_style_masks.signal_opposite_side != 0) {
		opposite_side = HasBit(_signal_style_masks.signal_opposite_side, GetTunnelBridgeSignalStyle(tile));
	}

	bool side = IsTrainSignalSideRight() ^ opposite_side;

	return GetTunnelBridgeSignalZNonRailCustom(tile, side, exit, GetTunnelBridgeDirection(tile));
}

void MarkTunnelBridgeSignalDirty(TileIndex tile, bool exit)
{
	if (_signal_sprite_oversized) {
		MarkTileDirtyByTile(tile, VMDF_NOT_MAP_MODE);
		return;
	}

	bool opposite_side = false;
	if (_signal_style_masks.signal_opposite_side != 0) {
		opposite_side = HasBit(_signal_style_masks.signal_opposite_side, GetTunnelBridgeSignalStyle(tile));
	}

	if (IsRailCustomBridgeHeadTile(tile)) {
		Trackdir td = exit ? GetTunnelBridgeExitTrackdir(tile) : GetTunnelBridgeEntranceTrackdir(tile);
		MarkSingleSignalDirtyAtZ(tile, td, opposite_side, GetTileMaxPixelZ(tile));
		return;
	}

	bool side = IsTrainSignalSideRight() ^ opposite_side;
	DiagDirection dir = GetTunnelBridgeDirection(tile);

	uint position;
	switch (dir) {
		default: NOT_REACHED();
		case DiagDirection::NE: position = 0; break;
		case DiagDirection::SE: position = 2; break;
		case DiagDirection::SW: position = 1; break;
		case DiagDirection::NW: position = 3; break;
	}

	static const Point SignalPositions[2][4] = {
		{   /*  X         X         Y         Y     Signals on the left side */
			{13,  3}, { 2, 13}, { 3,  4}, {13, 14}
		}, {/*  X         X         Y         Y     Signals on the right side */
			{14, 13}, { 3,  3}, {13,  2}, { 3, 13}
		}
	};

	uint x = TileX(tile) * TILE_SIZE + SignalPositions[side != exit][position].x;
	uint y = TileY(tile) * TILE_SIZE + SignalPositions[side != exit][position].y;

	int z = GetTunnelBridgeSignalZNonRailCustom(tile, side, exit, dir);

	Point pt = RemapCoords(x, y, z);
	MarkAllViewportsDirty(
			pt.x - SIGNAL_DIRTY_LEFT,
			pt.y - SIGNAL_DIRTY_TOP,
			pt.x + SIGNAL_DIRTY_RIGHT,
			pt.y + SIGNAL_DIRTY_BOTTOM,
			VMDF_NOT_MAP_MODE
	);
}

/**
 * @copydoc DrawTileProc
 *
 * Draws a tunnel of bridge tile.
 * For tunnels, this is rather simple, as you only need to draw the entrance.
 * Bridges are a bit more complex. base_offset is where the sprite selection comes into play
 * and it works a bit like a bitmask.<p> For bridge heads:
 * <ul><li>Bit 0: direction</li>
 * <li>Bit 1: northern or southern heads</li>
 * <li>Bit 2: Set if the bridge head is sloped</li>
 * <li>Bit 3 and more: Railtype Specific subset</li>
 * </ul>
 * Please note that in this code, "roads" are treated as railtype 1, whilst the real railtypes are 0, 2 and 3
 */
static void DrawTile_TunnelBridge(TileInfo *ti, DrawTileProcParams params)
{
	TransportType transport_type = GetTunnelBridgeTransportType(ti->tile);
	DiagDirection tunnelbridge_direction = GetTunnelBridgeDirection(ti->tile);

	if (IsTunnel(ti->tile)) {
		/* Front view of tunnel bounding boxes:
		 *
		 *   122223  <- BB_Z_SEPARATOR
		 *   1    3
		 *   1    3                1,3 = empty helper BB
		 *   1    3                  2 = SpriteCombine of tunnel-roof and catenary (tram & elrail)
		 *
		 */

		 /* Tunnel sprites are positioned at 15,15, but the bounding box covers most of the tile. */
		static constexpr DiagDirectionIndexArray<SpriteBounds> roof_bounds{{{
			{{0, 1, BB_Z_SEPARATOR}, {TILE_SIZE, TILE_SIZE - 1, 1}, {TILE_SIZE - 1, TILE_SIZE - 2, -BB_Z_SEPARATOR}}, // NE
			{{1, 0, BB_Z_SEPARATOR}, {TILE_SIZE - 1, TILE_SIZE, 1}, {TILE_SIZE - 2, TILE_SIZE - 1, -BB_Z_SEPARATOR}}, // SE
			{{0, 1, BB_Z_SEPARATOR}, {TILE_SIZE, TILE_SIZE - 1, 1}, {TILE_SIZE - 1, TILE_SIZE - 2, -BB_Z_SEPARATOR}}, // SW
			{{1, 0, BB_Z_SEPARATOR}, {TILE_SIZE - 1, TILE_SIZE, 1}, {TILE_SIZE - 2, TILE_SIZE - 1, -BB_Z_SEPARATOR}}, // NW
		}}};

		/* Catenary sprites are positioned at 0,0, with the same bounding box as above. */
		static constexpr DiagDirectionIndexArray<SpriteBounds> catenary_bounds{{{
			{{0, 1, BB_Z_SEPARATOR}, {TILE_SIZE, TILE_SIZE - 1, 1}, {0, -1, -BB_Z_SEPARATOR}}, // NE
			{{1, 0, BB_Z_SEPARATOR}, {TILE_SIZE - 1, TILE_SIZE, 1}, {-1, 0, -BB_Z_SEPARATOR}}, // SE
			{{0, 1, BB_Z_SEPARATOR}, {TILE_SIZE, TILE_SIZE - 1, 1}, {0, -1, -BB_Z_SEPARATOR}}, // SW
			{{1, 0, BB_Z_SEPARATOR}, {TILE_SIZE - 1, TILE_SIZE, 1}, {-1, 0, -BB_Z_SEPARATOR}}, // NW
		}}};

		static constexpr DiagDirectionIndexArray<SpriteBounds> rear_sep{{{
			{{}, {TILE_SIZE, 1, TILE_HEIGHT}, {}}, // NE
			{{}, {1, TILE_SIZE, TILE_HEIGHT}, {}}, // SE
			{{}, {TILE_SIZE, 1, TILE_HEIGHT}, {}}, // SW
			{{}, {1, TILE_SIZE, TILE_HEIGHT}, {}}, // NW
		}}};

		static constexpr DiagDirectionIndexArray<SpriteBounds> front_sep{{{
			{{0, TILE_SIZE - 1, 0}, {TILE_SIZE, 1, TILE_HEIGHT}, {}}, // NE
			{{TILE_SIZE - 1, 0, 0}, {1, TILE_SIZE, TILE_HEIGHT}, {}}, // SE
			{{0, TILE_SIZE - 1, 0}, {TILE_SIZE, 1, TILE_HEIGHT}, {}}, // SW
			{{TILE_SIZE - 1, 0, 0}, {1, TILE_SIZE, TILE_HEIGHT}, {}}, // NW
		}}};

		bool catenary = false;

		SpriteID image;
		SpriteID railtype_overlay = 0;
		if (transport_type == TransportType::Rail) {
			const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(ti->tile));
			image = rti->base_sprites.tunnel;
			if (rti->UsesOverlay()) {
				/* Check if the railtype has custom tunnel portals. */
				railtype_overlay = GetCustomRailSprite(rti, ti->tile, RailSpriteType::TunnelPortal);
				if (railtype_overlay != 0) image = SPR_RAILTYPE_TUNNEL_BASE; // Draw blank grass tunnel base.
			}
		} else {
			image = SPR_TUNNEL_ENTRY_REAR_ROAD;
		}

		if (HasTunnelBridgeSnowOrDesert(ti->tile)) image += railtype_overlay != 0 ? 8 : 32;

		image += to_underlying(tunnelbridge_direction) * 2;
		DrawGroundSprite(image, PAL_NONE);

		if (transport_type == TransportType::Road) {
			RoadType road_rt = GetRoadTypeRoad(ti->tile);
			RoadType tram_rt = GetRoadTypeTram(ti->tile);
			const RoadTypeInfo *road_rti = road_rt == INVALID_ROADTYPE ? nullptr : GetRoadTypeInfo(road_rt);
			const RoadTypeInfo *tram_rti = tram_rt == INVALID_ROADTYPE ? nullptr : GetRoadTypeInfo(tram_rt);
			uint sprite_offset = DiagDirToAxis(tunnelbridge_direction) == Axis::X ? 1 : 0;
			bool draw_underlay = true;

			/* Road underlay takes precedence over tram */
			if (road_rti != nullptr) {
				if (road_rti->UsesOverlay()) {
					SpriteID ground = GetCustomRoadSprite(road_rti, ti->tile, RoadSpriteType::Tunnel);
					if (ground != 0) {
						DrawGroundSprite(ground + to_underlying(tunnelbridge_direction), PAL_NONE);
						draw_underlay = false;
					}
				}
			} else {
				if (tram_rti->UsesOverlay()) {
					SpriteID ground = GetCustomRoadSprite(tram_rti, ti->tile, RoadSpriteType::Tunnel);
					if (ground != 0) {
						DrawGroundSprite(ground + to_underlying(tunnelbridge_direction), PAL_NONE);
						draw_underlay = false;
					}
				}
			}

			DrawRoadOverlays(ti, PAL_NONE, road_rti, tram_rti, sprite_offset, sprite_offset, draw_underlay);

			/* Road catenary takes precedence over tram */
			SpriteID catenary_sprite_base = 0;
			if (road_rti != nullptr && HasRoadCatenaryDrawn(road_rt)) {
				catenary_sprite_base = GetCustomRoadSprite(road_rti, ti->tile, RoadSpriteType::CatenaryFront);
				if (catenary_sprite_base == 0) {
					catenary_sprite_base = SPR_TRAMWAY_TUNNEL_WIRES;
				} else {
					catenary_sprite_base += NUM_SLOPES;
				}
			} else if (tram_rti != nullptr && HasRoadCatenaryDrawn(tram_rt)) {
				catenary_sprite_base = GetCustomRoadSprite(tram_rti, ti->tile, RoadSpriteType::CatenaryFront);
				if (catenary_sprite_base == 0) {
					catenary_sprite_base = SPR_TRAMWAY_TUNNEL_WIRES;
				} else {
					catenary_sprite_base += NUM_SLOPES;
				}
			}

			if (catenary_sprite_base != 0) {
				catenary = true;
				StartSpriteCombine();
				AddSortableSpriteToDraw(catenary_sprite_base + to_underlying(tunnelbridge_direction), PAL_NONE, *ti, catenary_bounds[tunnelbridge_direction], IsTransparencySet(TransparencyOption::Catenary));
			}
		} else {
			const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(ti->tile));
			if (rti->UsesOverlay()) {
				SpriteID surface = GetCustomRailSprite(rti, ti->tile, RailSpriteType::Tunnel);
				if (surface != 0) DrawGroundSprite(surface + to_underlying(tunnelbridge_direction), PAL_NONE);
			}

			/* PBS debugging, draw reserved tracks darker */
			if (_game_mode != GameMode::Menu && _settings_client.gui.show_track_reservation && HasTunnelReservation(ti->tile)) {
				if (rti->UsesOverlay()) {
					SpriteID overlay = GetCustomRailSprite(rti, ti->tile, RailSpriteType::Overlay);
					DrawGroundSprite(overlay + RailTrackOffset::X + to_underlying(DiagDirToAxis(tunnelbridge_direction)), PALETTE_CRASH);
				} else {
					DrawGroundSprite(DiagDirToAxis(tunnelbridge_direction) == Axis::X ? rti->base_sprites.single_x : rti->base_sprites.single_y, PALETTE_CRASH);
				}
			}

			if (HasRailCatenaryDrawn(GetRailType(ti->tile))) {
				/* Maybe draw pylons on the entry side */
				DrawRailCatenary(ti);

				catenary = true;
				StartSpriteCombine();
				/* Draw wire above the ramp */
				DrawRailCatenaryOnTunnel(ti);
			}
		}

		if (railtype_overlay != 0 && !catenary) StartSpriteCombine();

		AddSortableSpriteToDraw(image + 1, PAL_NONE, *ti, roof_bounds[tunnelbridge_direction], false);
		/* Draw railtype tunnel portal overlay if defined. */
		if (railtype_overlay != 0) AddSortableSpriteToDraw(railtype_overlay + to_underlying(tunnelbridge_direction), PAL_NONE, *ti, roof_bounds[tunnelbridge_direction], false);

		if (catenary || railtype_overlay != 0) EndSpriteCombine();

		/* Add helper BB for sprite sorting that separates the tunnel from things beside of it. */
		AddSortableSpriteToDraw(SPR_EMPTY_BOUNDING_BOX, PAL_NONE, *ti, rear_sep[tunnelbridge_direction]);
		AddSortableSpriteToDraw(SPR_EMPTY_BOUNDING_BOX, PAL_NONE, *ti, front_sep[tunnelbridge_direction]);

		/* Draw signals for tunnel. */
		if (IsTunnelBridgeWithSignalSimulation(ti->tile)) DrawTunnelBridgeRampSignal(ti);

		DrawBridgeMiddle(ti);
	} else { // IsBridge(ti->tile)
		if (transport_type == TransportType::Road && IsRoadCustomBridgeHead(ti->tile)) {
			DrawRoadBitsTunnelBridge(ti);
			DrawBridgeMiddle(ti);
			return;
		}
		if (transport_type == TransportType::Rail && IsRailCustomBridgeHead(ti->tile)) {
			const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(ti->tile));
			DrawTrackBits(ti, GetCustomBridgeHeadTrackBits(ti->tile));
			if (_display_opt.Test(DisplayOption::FullDetail)) {
				extern void DrawTrackDetails(const TileInfo *ti, const RailTypeInfo *rti, const RailGroundType rgt, PaletteID pal);
				DrawTrackDetails(ti, rti, GetTunnelBridgeGroundType(ti->tile), GetCompanyPalette(GetTileOwner(ti->tile)));
			}
			if (HasRailCatenaryDrawn(GetRailType(ti->tile), GetTileSecondaryRailTypeIfValid(ti->tile))) {
				DrawRailCatenary(ti);
			}

			if (IsTunnelBridgeWithSignalSimulation(ti->tile)) {
				extern void DrawSingleSignal(TileIndex tile, const RailTypeInfo *rti, Track track, SignalState condition,
						SignalOffsets image, uint pos, SignalType type, SignalVariant variant, const TraceRestrictProgram *prog, CustomSignalSpriteContext context);

				DiagDirection dir = GetTunnelBridgeDirection(ti->tile);
				SignalVariant variant = IsTunnelBridgeSemaphore(ti->tile) ? SignalVariant::Semaphore : SignalVariant::Electric;

				Track t = FindFirstTrack(GetAcrossTunnelBridgeTrackBits(ti->tile));
				auto draw_signals = [&](uint position, SignalOffsets image, DiagDirection towards) {
					if (dir == towards) {
						/* flip signal directions */
						position ^= 1;
						image = (SignalOffsets)(image ^ 1);
					}
					const TraceRestrictProgram *prog = IsTunnelBridgeRestrictedSignal(ti->tile) ? GetExistingTraceRestrictProgram(ti->tile, t) : nullptr;
					if (IsTunnelBridgeSignalSimulationEntrance(ti->tile)) {
						CustomSignalSpriteContext ctx = { CSSC_TUNNEL_BRIDGE_ENTRANCE };
						DrawSingleSignal(ti->tile, rti, t, GetTunnelBridgeEntranceSignalState(ti->tile), image, position, SignalType::Block, variant, prog, ctx);
					}
					if (IsTunnelBridgeSignalSimulationExit(ti->tile)) {
						SignalType type = SignalType::Block;
						if (IsTunnelBridgePBS(ti->tile)) {
							type = IsTunnelBridgeSignalSimulationEntrance(ti->tile) ? SignalType::Path : SignalType::PathOneWay;
						}
						CustomSignalSpriteContext ctx = { CSSC_TUNNEL_BRIDGE_EXIT };
						DrawSingleSignal(ti->tile, rti, t, GetTunnelBridgeExitSignalState(ti->tile), (SignalOffsets)(image ^ 1), position ^ 1, type, variant, prog, ctx);
					}
				};
				switch (t) {
					default: NOT_REACHED();
					case TRACK_X:     draw_signals( 8, SIGNAL_TO_SOUTHWEST, DiagDirection::SW); break;
					case TRACK_Y:     draw_signals(10, SIGNAL_TO_SOUTHEAST, DiagDirection::NW); break;
					case TRACK_UPPER: draw_signals( 4, SIGNAL_TO_WEST,      DiagDirection::NW); break;
					case TRACK_LOWER: draw_signals( 6, SIGNAL_TO_WEST,      DiagDirection::SW); break;
					case TRACK_LEFT:  draw_signals( 0, SIGNAL_TO_NORTH,     DiagDirection::NW); break;
					case TRACK_RIGHT: draw_signals( 2, SIGNAL_TO_NORTH,     DiagDirection::NE); break;
				}
			}

			DrawBridgeMiddle(ti);
			return;
		}

		const PalSpriteID *psid;
		int base_offset;
		bool ice = HasTunnelBridgeSnowOrDesert(ti->tile);

		if (transport_type == TransportType::Rail) {
			base_offset = GetRailTypeInfo(GetRailType(ti->tile))->bridge_offset;
			assert(base_offset != 8); // This one is used for roads
		} else {
			base_offset = 8;
		}

		/* as the lower 3 bits are used for other stuff, make sure they are clear */
		assert( (base_offset & 0x07) == 0x00);

		DrawFoundation(ti, GetBridgeFoundation(ti->tileh, DiagDirToAxis(tunnelbridge_direction)));
		bool is_custom_layout = false; // Set if rail/road bridge uses a custom layout.

		/* HACK Wizardry to convert the bridge ramp direction into a sprite offset */
		base_offset += (6 - to_underlying(tunnelbridge_direction)) % 4;

		/* Table number BRIDGE_PIECE_HEAD always refers to the bridge heads for any bridge type */
		if (transport_type != TransportType::Water) {
			BridgeType bridge_type = GetBridgeType(ti->tile);
			if (ti->tileh == SLOPE_FLAT) base_offset += 4; // sloped bridge head
			psid = &GetBridgeSpriteTable(bridge_type, BRIDGE_PIECE_HEAD)[base_offset];
			is_custom_layout = BridgeHasCustomSpriteTable(bridge_type, BRIDGE_PIECE_HEAD);
		} else {
			psid = _aqueduct_sprites + base_offset;
		}

		if (!ice) {
			TileIndex next = ti->tile + TileOffsByDiagDir(tunnelbridge_direction);
			if (ti->tileh != SLOPE_FLAT && ti->z == 0 && HasTileWaterClass(next) && GetWaterClass(next) == WaterClass::Sea) {
				DrawShoreTile(ti->tileh);
			} else {
				DrawClearLandTile(ti, 3);
			}
		} else {
			DrawGroundSprite(SPR_FLAT_SNOW_DESERT_TILE + SlopeToSpriteOffset(ti->tileh), PAL_NONE);
		}

		/* draw ramp */

		/* Draw Trambits and PBS Reservation as SpriteCombine */
		if (transport_type == TransportType::Road || transport_type == TransportType::Rail) StartSpriteCombine();

		/* HACK set the height of the BB of a sloped ramp to 1 so a vehicle on
		 * it doesn't disappear behind it
		 */
		/* Bridge heads are drawn solid no matter how invisibility/transparency is set */
		AddSortableSpriteToDraw(psid->sprite, psid->pal, *ti, {{}, {TILE_SIZE, TILE_SIZE, static_cast<uint8_t>(ti->tileh == SLOPE_FLAT ? 0 : TILE_HEIGHT)}, {}});

		if (transport_type == TransportType::Road) {
			uint offset = to_underlying(tunnelbridge_direction);
			int z = ti->z;
			if (ti->tileh != SLOPE_FLAT) {
				offset = (offset + 1) & 1;
				z += TILE_HEIGHT;
			} else {
				offset += 2;
			}

			/* DrawBridgeRoadBits() calls EndSpriteCombine() and StartSpriteCombine() */
			DrawBridgeRoadBits(ti->tile, ti->x, ti->y, z, offset, true, is_custom_layout);

			EndSpriteCombine();
		} else if (transport_type == TransportType::Rail) {
			const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(ti->tile));
			if (is_custom_layout || rti->UsesOverlay()) {
				SpriteID surface = rti->UsesOverlay() ? GetCustomRailSprite(rti, ti->tile, RailSpriteType::Bridge) : rti->base_sprites.bridge_deck;
				if (surface != 0) {
					if (HasBridgeFlatRamp(ti->tileh, DiagDirToAxis(tunnelbridge_direction))) {
						AddSortableSpriteToDraw(surface + ((DiagDirToAxis(tunnelbridge_direction) == Axis::X) ? RailTrackBridgeOffset::X : RailTrackBridgeOffset::Y), PAL_NONE, *ti, {{0, 0, TILE_HEIGHT}, {TILE_SIZE, TILE_SIZE, 0}, {}});
					} else {
						AddSortableSpriteToDraw(surface + RailTrackBridgeOffset::Slope + to_underlying(tunnelbridge_direction), PAL_NONE, *ti, {{}, {TILE_SIZE, TILE_SIZE, TILE_HEIGHT}, {}});
					}
				}
			}

			/* PBS debugging, draw reserved tracks darker */
			if (_game_mode != GameMode::Menu && _settings_client.gui.show_track_reservation && GetBridgeReservationTrackBits(ti->tile) != TRACK_BIT_NONE) {
				if (rti->UsesOverlay()) {
					SpriteID overlay = GetCustomRailSprite(rti, ti->tile, RailSpriteType::Overlay);
					if (HasBridgeFlatRamp(ti->tileh, DiagDirToAxis(tunnelbridge_direction))) {
						AddSortableSpriteToDraw(overlay + RailTrackOffset::X + to_underlying(DiagDirToAxis(tunnelbridge_direction)), PALETTE_CRASH, *ti, {{0, 0, TILE_HEIGHT}, {TILE_SIZE, TILE_SIZE, 0}, {}});
					} else {
						AddSortableSpriteToDraw(overlay + RailTrackOffset::SlopeNE + to_underlying(tunnelbridge_direction), PALETTE_CRASH, *ti, {{}, {TILE_SIZE, TILE_SIZE, TILE_HEIGHT}, {}});
					}
				} else {
					if (HasBridgeFlatRamp(ti->tileh, DiagDirToAxis(tunnelbridge_direction))) {
						AddSortableSpriteToDraw(DiagDirToAxis(tunnelbridge_direction) == Axis::X ? rti->base_sprites.single_x : rti->base_sprites.single_y, PALETTE_CRASH, *ti, {{0, 0, TILE_HEIGHT}, {TILE_SIZE, TILE_SIZE, 0}, {}});
					} else {
						AddSortableSpriteToDraw(rti->base_sprites.single_sloped + to_underlying(tunnelbridge_direction), PALETTE_CRASH, *ti, {{}, {TILE_SIZE, TILE_SIZE, TILE_HEIGHT}, {}});
					}
				}
			}

			EndSpriteCombine();
			if (HasRailCatenaryDrawn(GetRailType(ti->tile))) {
				DrawRailCatenary(ti);
			}
		}

		/* Draw signals for bridge ramps. */
		if (IsTunnelBridgeWithSignalSimulation(ti->tile)) DrawTunnelBridgeRampSignal(ti);

		DrawBridgeMiddle(ti);
	}
}


/**
 * Compute bridge piece. Computes the bridge piece to display depending on the position inside the bridge.
 * bridges pieces sequence (middle parts).
 * Note that it is not covering the bridge heads, which are always referenced by the same sprite table.
 * bridge len 1: BRIDGE_PIECE_NORTH
 * bridge len 2: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_SOUTH
 * bridge len 3: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_MIDDLE_ODD   BRIDGE_PIECE_SOUTH
 * bridge len 4: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_SOUTH
 * bridge len 5: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_MIDDLE_EVEN  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_SOUTH
 * bridge len 6: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_SOUTH
 * bridge len 7: BRIDGE_PIECE_NORTH  BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_MIDDLE_ODD   BRIDGE_PIECE_INNER_NORTH  BRIDGE_PIECE_INNER_SOUTH  BRIDGE_PIECE_SOUTH
 * #0 - always as first, #1 - always as last (if len>1)
 * #2,#3 are to pair in order
 * for odd bridges: #5 is going in the bridge middle if on even position, #4 on odd (counting from 0)
 * @param north Northernmost tile of bridge
 * @param south Southernmost tile of bridge
 * @return Index of bridge piece
 */
static BridgePieces CalcBridgePiece(uint north, uint south)
{
	if (north == 1) {
		return BRIDGE_PIECE_NORTH;
	} else if (south == 1) {
		return BRIDGE_PIECE_SOUTH;
	} else if (north < south) {
		return north & 1 ? BRIDGE_PIECE_INNER_SOUTH : BRIDGE_PIECE_INNER_NORTH;
	} else if (north > south) {
		return south & 1 ? BRIDGE_PIECE_INNER_NORTH : BRIDGE_PIECE_INNER_SOUTH;
	} else {
		return north & 1 ? BRIDGE_PIECE_MIDDLE_EVEN : BRIDGE_PIECE_MIDDLE_ODD;
	}
}

BridgePiecePillarFlags GetBridgeTilePillarFlags(TileIndex tile, TileIndex northern_bridge_end, TileIndex southern_bridge_end, BridgeType bridge_type, TransportType bridge_transport_type)
{
	if (bridge_transport_type == TransportType::Water) return BPPF_ALL_CORNERS;

	BridgePieces piece = CalcBridgePiece(
		GetTunnelBridgeLength(tile, northern_bridge_end) + 1,
		GetTunnelBridgeLength(tile, southern_bridge_end) + 1
	);
	assert(piece < BRIDGE_PIECE_HEAD);

	const BridgeSpec *spec = GetBridgeSpec(bridge_type);
	const Axis axis = TileX(northern_bridge_end) == TileX(southern_bridge_end) ? Axis::Y : Axis::X;
	if (!HasBit(spec->ctrl_flags, BSCF_INVALID_PILLAR_FLAGS)) {
		return (BridgePiecePillarFlags) spec->pillar_flags[piece * 2 + (axis == Axis::X ? 1 : 0)];
	} else {
		uint base_offset;
		if (bridge_transport_type == TransportType::Rail) {
			base_offset = GetRailTypeInfo(GetRailType(southern_bridge_end))->bridge_offset;
		} else {
			base_offset = 8;
		}

		const PalSpriteID *psid = &GetBridgeSpriteTable(bridge_type, piece)[base_offset];
		if (axis == Axis::Y) psid += 4;
		return (BridgePiecePillarFlags) (psid[2].sprite != 0 ? BPPF_ALL_CORNERS : 0);
	}
}

BridgePieceDebugInfo GetBridgePieceDebugInfo(TileIndex tile)
{
	TileIndex rampnorth = GetNorthernBridgeEnd(tile);
	TileIndex rampsouth = GetSouthernBridgeEnd(tile);

	BridgePieces piece = CalcBridgePiece(
		GetTunnelBridgeLength(tile, rampnorth) + 1,
		GetTunnelBridgeLength(tile, rampsouth) + 1
	);
	BridgePiecePillarFlags pillar_flags = GetBridgeTilePillarFlags(tile, rampnorth, rampsouth, GetBridgeType(rampnorth), GetTunnelBridgeTransportType(rampnorth));
	const Axis axis = TileX(rampnorth) == TileX(rampsouth) ? Axis::Y : Axis::X;
	uint pillar_index = piece * 2 + (axis == Axis::Y ? 1 : 0);
	return { piece, pillar_flags, pillar_index };
}

/**
 * Draw the middle bits of a bridge.
 * @param ti Tile information of the tile to draw it on.
 */
void DrawBridgeMiddle(const TileInfo *ti)
{
	/* Sectional view of bridge bounding boxes:
	 *
	 *  1           2                                1,2 = SpriteCombine of Bridge front/(back&floor) and RoadCatenary
	 *  1           2                                  3 = empty helper BB
	 *  1     7     2                                4,5 = pillars under higher bridges
	 *  1 6 88888 6 2                                  6 = elrail-pylons
	 *  1 6 88888 6 2                                  7 = elrail-wire
	 *  1 6 88888 6 2  <- TILE_HEIGHT                  8 = rail-vehicle on bridge
	 *  3333333333333  <- BB_Z_SEPARATOR
	 *                 <- unused
	 *    4       5    <- BB_HEIGHT_UNDER_BRIDGE
	 *    4       5
	 *    4       5
	 *
	 */

	if (!IsBridgeAbove(ti->tile)) return;

	TileIndex rampnorth = GetNorthernBridgeEnd(ti->tile);
	TileIndex rampsouth = GetSouthernBridgeEnd(ti->tile);
	TransportType transport_type = GetTunnelBridgeTransportType(rampsouth);
	bool is_custom_layout; // Set if rail/road bridge uses a custom layout.

	Axis axis = GetBridgeAxis(ti->tile);
	BridgePieces piece = CalcBridgePiece(
		GetTunnelBridgeLength(ti->tile, rampnorth) + 1,
		GetTunnelBridgeLength(ti->tile, rampsouth) + 1
	);

	const PalSpriteID *psid;
	bool drawfarpillar;
	if (transport_type != TransportType::Water) {
		BridgeType type =  GetBridgeType(rampsouth);
		drawfarpillar = !HasBit(GetBridgeSpec(type)->flags, 0);

		uint base_offset;
		if (transport_type == TransportType::Rail) {
			base_offset = GetRailTypeInfo(GetRailType(rampsouth))->bridge_offset;
		} else {
			base_offset = 8;
		}

		psid = &GetBridgeSpriteTable(type, piece)[base_offset];
		is_custom_layout = BridgeHasCustomSpriteTable(type, piece);
	} else {
		drawfarpillar = true;
		psid = _aqueduct_sprites;
		is_custom_layout = false;
	}

	if (axis != Axis::X) psid += 4;

	int x = ti->x;
	int y = ti->y;
	uint bridge_z = GetBridgePixelHeight(rampsouth);
	int z = bridge_z - BRIDGE_Z_START;

	/* Add a bounding box that separates the bridge from things below it. */
	ViewportSortableSpriteSpecialFlags special_flags = VSSF_NONE;
	if (IsPlainRailTile(ti->tile) && (GetTrackBits(ti->tile) & (TRACK_BIT_LEFT | TRACK_BIT_RIGHT | TRACK_BIT_LOWER)) != 0) {
		/* Problematic diagonal rail track is underneath this bridge */
		special_flags = VSSSF_SORT_SPECIAL | VSSSF_SORT_SORT_BRIDGE_BB;
	}
	AddSortableSpriteToDraw(SPR_EMPTY_BOUNDING_BOX, PAL_NONE, x, y, bridge_z - TILE_HEIGHT + BB_Z_SEPARATOR, {{}, {TILE_SIZE, TILE_SIZE, 1}, {}}, false, nullptr, special_flags);

	/* Draw Trambits as SpriteCombine */
	if (transport_type == TransportType::Road || transport_type == TransportType::Rail) StartSpriteCombine();

	/* Draw floor and far part of bridge*/
	if (!IsInvisibilitySet(TransparencyOption::Bridges)) {
		if (axis == Axis::X) {
			AddSortableSpriteToDraw(psid->sprite, psid->pal, x, y, z, {{0, 0, BRIDGE_Z_START}, {TILE_SIZE, 1, 40}, {0, 0, -BRIDGE_Z_START}}, IsTransparencySet(TransparencyOption::Bridges));
		} else {
			AddSortableSpriteToDraw(psid->sprite, psid->pal, x, y, z, {{0, 0, BRIDGE_Z_START}, {1, TILE_SIZE, 40}, {0, 0, -BRIDGE_Z_START}}, IsTransparencySet(TransparencyOption::Bridges));
		}
	}

	psid++;

	if (transport_type == TransportType::Road) {
		/* DrawBridgeRoadBits() calls EndSpriteCombine() and StartSpriteCombine() */
		DrawBridgeRoadBits(rampsouth, x, y, bridge_z, to_underlying(OtherAxis(axis)), false, is_custom_layout);
	} else if (transport_type == TransportType::Rail) {
		const RailTypeInfo *rti = GetRailTypeInfo(GetRailType(rampsouth));
		if ((is_custom_layout || rti->UsesOverlay()) && !IsInvisibilitySet(TransparencyOption::Bridges)) {
			SpriteID surface = rti->UsesOverlay() ? GetCustomRailSprite(rti, rampsouth, RailSpriteType::Bridge, TileContext::OnBridge) : rti->base_sprites.bridge_deck;
			if (surface != 0) {
				AddSortableSpriteToDraw(surface + to_underlying(axis), PAL_NONE, x, y, bridge_z, {{}, {TILE_SIZE, TILE_SIZE, 0}, {}}, IsTransparencySet(TransparencyOption::Bridges));
			}
		}

		if (_game_mode != GameMode::Menu && _settings_client.gui.show_track_reservation && !IsInvisibilitySet(TransparencyOption::Bridges)
				&& !IsTunnelBridgeWithSignalSimulation(rampnorth) && (HasAcrossBridgeReservation(rampnorth) || HasAcrossBridgeReservation(rampsouth))) {
			if (rti->UsesOverlay()) {
				SpriteID overlay = GetCustomRailSprite(rti, rampnorth, RailSpriteType::Overlay, TileContext::OnBridge);
				AddSortableSpriteToDraw(overlay + RailTrackOffset::X + to_underlying(axis), PALETTE_CRASH, ti->x, ti->y, bridge_z, {{}, {TILE_SIZE, TILE_SIZE, 0}, {}}, IsTransparencySet(TransparencyOption::Bridges));
			} else {
				AddSortableSpriteToDraw(axis == Axis::X ? rti->base_sprites.single_x : rti->base_sprites.single_y, PALETTE_CRASH, ti->x, ti->y, bridge_z, {{}, {TILE_SIZE, TILE_SIZE, 0}, {}}, IsTransparencySet(TransparencyOption::Bridges));
			}
		}

		EndSpriteCombine();

		if (HasRailCatenaryDrawn(GetRailType(rampsouth))) {
			DrawRailCatenaryOnBridge(ti);
		}
		if (!IsInvisibilitySet(TransparencyOption::Bridges) || _settings_client.gui.always_show_bridge_middle_signals) {
			if (IsTunnelBridgeSignalSimulationEntrance(rampsouth)) DrawBridgeSignalOnMiddlePart(ti, rampsouth, rampnorth, z);
			if (IsTunnelBridgeSignalSimulationEntrance(rampnorth)) DrawBridgeSignalOnMiddlePart(ti, rampnorth, rampsouth, z);
		}
	}

	/* draw roof, the component of the bridge which is logically between the vehicle and the camera */
	if (!IsInvisibilitySet(TransparencyOption::Bridges)) {
		if (axis == Axis::X) {
			y += 12;
			if (psid->sprite & SPRITE_MASK) AddSortableSpriteToDraw(psid->sprite, psid->pal, x, y, z, {{0, 3, BRIDGE_Z_START}, {TILE_SIZE, 1, 40}, {0, -3, -BRIDGE_Z_START}}, IsTransparencySet(TransparencyOption::Bridges));
		} else {
			x += 12;
			if (psid->sprite & SPRITE_MASK) AddSortableSpriteToDraw(psid->sprite, psid->pal, x, y, z, {{3, 0, BRIDGE_Z_START}, {1, TILE_SIZE, 40}, {-3, 0, -BRIDGE_Z_START}}, IsTransparencySet(TransparencyOption::Bridges));
		}
	}

	/* Draw TramFront as SpriteCombine */
	if (transport_type == TransportType::Road) EndSpriteCombine();

	/* Do not draw anything more if bridges are invisible */
	if (IsInvisibilitySet(TransparencyOption::Bridges)) return;

	psid++;
	DrawBridgePillars(*psid, ti, axis, drawfarpillar, x, y, z);
}


/** @copydoc GetSlopePixelZProc */
static int GetSlopePixelZ_TunnelBridge(TileIndex tile, uint x, uint y, bool ground_vehicle)
{
	auto [tileh, z] = GetTilePixelSlope(tile);

	x &= 0xF;
	y &= 0xF;

	if (IsTunnel(tile)) {
		/* In the tunnel entrance? */
		if (ground_vehicle) return z;
	} else { // IsBridge(tile)
		if (IsCustomBridgeHeadTile(tile)) {
			return z + TILE_HEIGHT + (IsSteepSlope(tileh) ? TILE_HEIGHT : 0);
		}

		DiagDirection dir = GetTunnelBridgeDirection(tile);
		z += ApplyPixelFoundationToSlope(GetBridgeFoundation(tileh, DiagDirToAxis(dir)), tileh);

		/* On the bridge ramp? */
		if (ground_vehicle) {
			if (tileh != SLOPE_FLAT) return z + TILE_HEIGHT;

			switch (dir) {
				default: NOT_REACHED();
				case DiagDirection::NE: tileh = SLOPE_NE; break;
				case DiagDirection::SE: tileh = SLOPE_SE; break;
				case DiagDirection::SW: tileh = SLOPE_SW; break;
				case DiagDirection::NW: tileh = SLOPE_NW; break;
			}
		}
	}

	return z + GetPartialPixelZ(x, y, tileh);
}

/** @copydoc GetFoundationProc */
static Foundation GetFoundation_TunnelBridge(TileIndex tile, Slope tileh)
{
	if (IsCustomBridgeHeadTile(tile)) return Foundation::Leveled;
	return IsTunnel(tile) ? Foundation::None : GetBridgeFoundation(tileh, DiagDirToAxis(GetTunnelBridgeDirection(tile)));
}

/** @copydoc GetTileDescProc */
static void GetTileDesc_TunnelBridge(TileIndex tile, TileDesc &td)
{
	TransportType tt = GetTunnelBridgeTransportType(tile);

	if (IsTunnel(tile)) {
		if (Tunnel::GetByTile(tile)->is_chunnel) {
			td.str = (tt == TransportType::Rail) ? IsTunnelBridgeWithSignalSimulation(tile) ? STR_LAI_TUNNEL_DESCRIPTION_RAILROAD_SIGNAL_CHUNNEL : STR_LAI_TUNNEL_DESCRIPTION_RAILROAD_CHUNNEL : STR_LAI_TUNNEL_DESCRIPTION_ROAD_CHUNNEL;
		} else {
			td.str = (tt == TransportType::Rail) ? IsTunnelBridgeWithSignalSimulation(tile) ? STR_LAI_TUNNEL_DESCRIPTION_RAILROAD_SIGNAL : STR_LAI_TUNNEL_DESCRIPTION_RAILROAD : STR_LAI_TUNNEL_DESCRIPTION_ROAD;
		}
	} else { // IsBridge(tile)
		td.str = (tt == TransportType::Water) ? STR_LAI_BRIDGE_DESCRIPTION_AQUEDUCT : IsTunnelBridgeWithSignalSimulation(tile) ? STR_LAI_BRIDGE_DESCRIPTION_RAILROAD_SIGNAL : GetBridgeSpec(GetBridgeType(tile))->transport_name[to_underlying(tt)];
	}

	if (tt == TransportType::Rail) {
		uint8_t style = GetTunnelBridgeSignalStyle(tile);
		if (style > 0) {
			/* Add suffix about signal style */
			td.dparam[0] = td.str;
			td.dparam[1] = _new_signal_styles[style - 1].name;
			td.str = STR_LAI_RAIL_DESCRIPTION_TRACK_SIGNAL_STYLE;
		}
		if (IsTunnelBridgeWithSignalSimulation(tile) && IsTunnelBridgeRestrictedSignal(tile)) {
			td.dparam[3] = td.dparam[2];
			td.dparam[2] = td.dparam[1];
			td.dparam[1] = td.dparam[0];
			td.dparam[0] = td.str;
			td.str = STR_LAI_RAIL_DESCRIPTION_RESTRICTED_SIGNAL;
		}
	}
	td.owner[0] = GetTileOwner(tile);

	if (tt == TransportType::Road) {
		Owner road_owner = INVALID_OWNER;
		Owner tram_owner = INVALID_OWNER;
		RoadType road_rt = GetRoadTypeRoad(tile);
		RoadType tram_rt = GetRoadTypeTram(tile);
		if (road_rt != INVALID_ROADTYPE) {
			const RoadTypeInfo *rti = GetRoadTypeInfo(road_rt);
			td.roadtype = rti->strings.name;
			td.road_speed = rti->max_speed / 2;
			road_owner = GetRoadOwner(tile, RoadTramType::Road);
		}
		if (tram_rt != INVALID_ROADTYPE) {
			const RoadTypeInfo *rti = GetRoadTypeInfo(tram_rt);
			td.tramtype = rti->strings.name;
			td.tram_speed = rti->max_speed / 2;
			tram_owner = GetRoadOwner(tile, RoadTramType::Tram);
		}

		/* Is there a mix of owners? */
		if ((tram_owner != INVALID_OWNER && tram_owner != td.owner[0]) ||
				(road_owner != INVALID_OWNER && road_owner != td.owner[0])) {
			uint i = 1;
			if (road_owner != INVALID_OWNER) {
				td.owner_type[i] = STR_LAND_AREA_INFORMATION_ROAD_OWNER;
				td.owner[i] = road_owner;
				i++;
			}
			if (tram_owner != INVALID_OWNER) {
				td.owner_type[i] = STR_LAND_AREA_INFORMATION_TRAM_OWNER;
				td.owner[i] = tram_owner;
			}
		}

		if (!IsTunnel(tile)) {
			uint16_t spd = GetBridgeSpec(GetBridgeType(tile))->speed;
			/* road speed special-cases 0 as unlimited, hides display of limit etc. */
			if (spd == UINT16_MAX) spd = 0;
			if (road_rt != INVALID_ROADTYPE && (td.road_speed == 0 || spd < td.road_speed)) td.road_speed = spd;
			if (tram_rt != INVALID_ROADTYPE && (td.tram_speed == 0 || spd < td.tram_speed)) td.tram_speed = spd;
		}
	}

	if (tt == TransportType::Rail) {
		RailType rt = GetRailType(tile);
		const RailTypeInfo *rti = GetRailTypeInfo(rt);
		td.rail_speed = rti->max_speed;
		td.railtype = rti->strings.name;
		RailType secondary_rt = GetTileSecondaryRailTypeIfValid(tile);
		if (secondary_rt != rt && secondary_rt != INVALID_RAILTYPE) {
			const RailTypeInfo *secondary_rti = GetRailTypeInfo(secondary_rt);
			td.rail_speed2 = secondary_rti->max_speed;
			td.railtype2 = secondary_rti->strings.name;
		}

		if (!IsTunnel(tile)) {
			uint16_t spd = GetBridgeSpec(GetBridgeType(tile))->speed;
			/* rail speed special-cases 0 as unlimited, hides display of limit etc. */
			if (spd == UINT16_MAX) spd = 0;
			if (td.rail_speed == 0 || spd < td.rail_speed) {
				td.rail_speed = spd;
			}
		}
	}
}

static const DiagDirectionIndexArray<std::array<RailGroundType, 5>> _tunnel_bridge_fence_table = {{{
	{ // DiagDirection::NE
		RailGroundType::FenceNW,
		RailGroundType::FenceSE,
		RailGroundType::FenceSW,
		RailGroundType::FenceVert2,
		RailGroundType::FenceHoriz1,
	},
	{ // DiagDirection::SE
		RailGroundType::FenceNW,
		RailGroundType::FenceNE,
		RailGroundType::FenceSW,
		RailGroundType::FenceVert2,
		RailGroundType::FenceHoriz2,
	},
	{ // DiagDirection::SW
		RailGroundType::FenceNW,
		RailGroundType::FenceSE,
		RailGroundType::FenceNE,
		RailGroundType::FenceVert1,
		RailGroundType::FenceHoriz2,
	},
	{ // DiagDirection::NW
		RailGroundType::FenceSE,
		RailGroundType::FenceNE,
		RailGroundType::FenceSW,
		RailGroundType::FenceVert1,
		RailGroundType::FenceHoriz1,
	},
}}};

RailGroundType GetTunnelBridgeGroundType(TileIndex tile)
{
	uint8_t ground_bits = GetTunnelBridgeGroundBits(tile);
	if (ground_bits == 0) return RailGroundType::Grass;
	if (ground_bits == 1) return RailGroundType::SnowOrDesert;
	if (ground_bits == 2) return RailGroundType::Barren;
	return _tunnel_bridge_fence_table[GetTunnelBridgeDirection(tile)][ground_bits - 3];
}

static uint8_t MapTunnelBridgeGroundTypeBits(TileIndex tile, RailGroundType type)
{
	uint8_t ground_bits;
	switch (type) {
		case RailGroundType::Barren:
			ground_bits = 2;
			break;

		case RailGroundType::Grass:
			ground_bits = 0;
			break;

		case RailGroundType::FenceNW:
			ground_bits = 3;
			break;

		case RailGroundType::FenceSE:
			ground_bits = GetTunnelBridgeDirection(tile) == DiagDirection::NW ? 3 : 4;
			break;

		case RailGroundType::FenceNE:
			ground_bits = GetTunnelBridgeDirection(tile) == DiagDirection::SW ? 5 : 4;
			break;

		case RailGroundType::FenceSW:
			ground_bits = 5;
			break;

		case RailGroundType::FenceVert1:
		case RailGroundType::FenceVert2:
			ground_bits = 6;
			break;

		case RailGroundType::FenceHoriz1:
		case RailGroundType::FenceHoriz2:
			ground_bits = 7;
			break;

		case RailGroundType::SnowOrDesert:
			ground_bits = 1;
			break;

		default:
			NOT_REACHED();
	}
	return ground_bits;
}

/** @copydoc TileLoopProc */
static void TileLoop_TunnelBridge(TileIndex tile)
{
	const uint8_t old_ground_bits = GetTunnelBridgeGroundBits(tile);
	bool snow_or_desert = false;
	switch (_settings_game.game_creation.landscape) {
		case LandscapeType::Arctic: {
			/* As long as we do not have a snow density, we want to use the density
			 * from the entry edge. For tunnels this is the lowest point for bridges the highest point.
			 * (Independent of foundations) */
			if (IsBridge(tile)) {
				snow_or_desert = IsTileMaxZAbove(tile, GetSnowLine());
			} else {
				snow_or_desert = IsTileZAbove(tile, GetSnowLine());
			}
			break;
		}

		case LandscapeType::Tropic:
			snow_or_desert = (GetTropicZone(tile) == TropicZone::Desert);
			break;

		default:
			break;
	}

	RailGroundType new_ground;
	if (snow_or_desert) {
		new_ground = RailGroundType::SnowOrDesert;
	} else {
		new_ground = RailGroundType::Grass;
		if (IsRailCustomBridgeHeadTile(tile) && old_ground_bits != 2) { // wait until bottom is green
			/* determine direction of fence */
			TrackBits rail = GetCustomBridgeHeadTrackBits(tile);
			extern RailGroundType RailTrackToFence(TileIndex tile, TrackBits rail);
			new_ground = RailTrackToFence(tile, rail);
		}
	}
	uint8_t ground_bits = MapTunnelBridgeGroundTypeBits(tile, new_ground);
	if (ground_bits != old_ground_bits) {
		SetTunnelBridgeGroundBits(tile, ground_bits);
		MarkTileDirtyByTile(tile);
	}
}

/** @copydoc ClickTileProc */
static bool ClickTile_TunnelBridge(TileIndex tile)
{
	if (IsCtrlPressed() && IsTunnelBridgeWithSignalSimulation(tile)) {
		TrackBits trackbits = TrackdirBitsToTrackBits(GetTileTrackdirBits(tile, TransportType::Rail, 0));

		if (trackbits & TRACK_BIT_VERT) { // N-S direction
			trackbits = (_tile_fract_coords.x <= _tile_fract_coords.y) ? TRACK_BIT_RIGHT : TRACK_BIT_LEFT;
		}

		if (trackbits & TRACK_BIT_HORZ) { // E-W direction
			trackbits = (_tile_fract_coords.x + _tile_fract_coords.y <= 15) ? TRACK_BIT_UPPER : TRACK_BIT_LOWER;
		}

		Track track = FindFirstTrack(trackbits);
		if (HasTrack(GetAcrossTunnelBridgeTrackBits(tile), track)) {
			ShowTraceRestrictProgramWindow(tile, track);
			return true;
		}
	}

	/* Show vehicles found in tunnel. */
	if (IsTunnelTile(tile)) {
		TileIndex tile_end = GetOtherTunnelBridgeEnd(tile);
		VehicleType veh_type = GetTunnelBridgeTransportType(tile) == TransportType::Rail ? VehicleType::Train : VehicleType::Road;

		std::vector<const Vehicle *> candidates;
		for (TileIndex test_tile : { tile, tile_end }) {
			for (const Vehicle *v = GetFirstVehicleOnTile(test_tile, veh_type); v != nullptr; v = v->HashTileNext()) {
				if (v->IsMovingFront()) candidates.push_back(v->First());
			}
		}
		std::sort(candidates.begin(), candidates.end(), [&](const Vehicle *a, const Vehicle *b) {
			return a->index < b->index;
		});

		/* No more than 20 windows open */
		if (candidates.size() > 20) candidates.resize(20);

		for (const Vehicle *v : candidates) {
			ShowVehicleViewWindow(v);
		}

		if (!candidates.empty()) return true;
	}
	return false;
}

extern const TrackBits _road_trackbits[16];

/** @copydoc GetTileTrackStatusProc */
static TrackStatus GetTileTrackStatus_TunnelBridge(TileIndex tile, TransportType mode, uint sub_mode, DiagDirection side)
{
	TransportType transport_type = GetTunnelBridgeTransportType(tile);
	if (transport_type != mode || (transport_type == TransportType::Road && !HasTileRoadType(tile, static_cast<RoadTramType>(GB(sub_mode, 0, 8))))) return {};

	DiagDirection dir = GetTunnelBridgeDirection(tile);

	if (side != DiagDirection::Invalid && side == dir) return {};

	TrackBits bits;
	if (mode == TransportType::Road && IsRoadCustomBridgeHeadTile(tile)) {
		bits = _road_trackbits[GetCustomBridgeHeadRoadBits(tile, static_cast<RoadTramType>(GB(sub_mode, 0, 8))).base()];
	} else {
		bits = (mode == TransportType::Rail) ? GetTunnelBridgeTrackBits(tile) : DiagDirToDiagTrackBits(dir);
	}

	DisallowedRoadDirections drd = DRD_NONE;
	if (mode == TransportType::Road && static_cast<RoadTramType>(GB(sub_mode, 0, 8)) == RoadTramType::Road) {
		RoadCachedOneWayState rcows = GetRoadCachedOneWayState(tile);
		switch (rcows) {
			case RCOWS_NORMAL:
			case RCOWS_NON_JUNCTION_A:
			case RCOWS_NON_JUNCTION_B:
			case RCOWS_NO_ACCESS:
				drd = (DisallowedRoadDirections)rcows;
				break;

			default:
				NOT_REACHED();
		}
	}
	const uint drd_to_multiplier[DRD_END.base()] = { 0x101, 0x100, 0x1, 0x0 };
	return {static_cast<TrackdirBits>(bits * drd_to_multiplier[drd.base()]), TRACKDIR_BIT_NONE};
}

static void UpdateRoadTunnelBridgeInfrastructure(TileIndex begin, TileIndex end, bool add) {
	/* A full diagonal road has two road bits. */
	const uint half_middle_len = GetTunnelBridgeLength(begin, end) * TUNNELBRIDGE_TRACKBIT_FACTOR;
	const uint half_len = half_middle_len + (2 * TUNNELBRIDGE_TRACKBIT_FACTOR);

	for (TileIndex t : { begin, end }) {
		for (RoadTramType rtt : ROADTRAMTYPES_ALL) {
			RoadType rt = GetRoadType(t, rtt);
			if (rt == INVALID_ROADTYPE) continue;
			Company * const c = Company::GetIfValid(GetRoadOwner(t, rtt));
			if (c != nullptr) {
				uint infra = 0;
				if (IsBridge(t)) {
					const RoadBits bits = GetCustomBridgeHeadRoadBits(t, rtt);
					infra += CountBits(bits) * TUNNELBRIDGE_TRACKBIT_FACTOR;
					if (bits.Any(DiagDirToRoadBits(GetTunnelBridgeDirection(t)))) {
						infra += half_middle_len;
					}
				} else {
					infra += half_len;
				}
				if (add) {
					c->infrastructure.road[rt] += infra;
				} else {
					c->infrastructure.road[rt] -= infra;
				}
			}
		}
	}
}

void AddRoadTunnelBridgeInfrastructure(TileIndex begin, TileIndex end) {
	UpdateRoadTunnelBridgeInfrastructure(begin, end, true);
}

void SubtractRoadTunnelBridgeInfrastructure(TileIndex begin, TileIndex end) {
	UpdateRoadTunnelBridgeInfrastructure(begin, end, false);
}

static void UpdateRailTunnelBridgeInfrastructure(Company *c, TileIndex begin, TileIndex end, bool add) {
	const uint middle_len = GetTunnelBridgeLength(begin, end) * TUNNELBRIDGE_TRACKBIT_FACTOR;

	if (c != nullptr) {
		uint primary_count = middle_len + GetTunnelBridgeHeadOnlyPrimaryRailInfrastructureCount(begin) + GetTunnelBridgeHeadOnlyPrimaryRailInfrastructureCount(end);
		if (add) {
			c->infrastructure.rail[GetRailType(begin)] += primary_count;
		} else {
			c->infrastructure.rail[GetRailType(begin)] -= primary_count;
		}

		auto add_secondary_railtype = [&](TileIndex t) {
			uint secondary_count = GetTunnelBridgeHeadOnlySecondaryRailInfrastructureCount(t);
			if (secondary_count) {
				if (add) {
					c->infrastructure.rail[GetSecondaryRailType(t)] += secondary_count;
				} else {
					c->infrastructure.rail[GetSecondaryRailType(t)] -= secondary_count;
				}
			}
		};
		add_secondary_railtype(begin);
		add_secondary_railtype(end);

		if (IsTunnelBridgeWithSignalSimulation(begin)) {
			if (add) {
				c->infrastructure.signal += GetTunnelBridgeSignalSimulationSignalCount(begin, end);
			} else {
				c->infrastructure.signal -= GetTunnelBridgeSignalSimulationSignalCount(begin, end);
			}
		}
	}
}

void AddRailTunnelBridgeInfrastructure(Company *c, TileIndex begin, TileIndex end) {
	UpdateRailTunnelBridgeInfrastructure(c, begin, end, true);
}

void SubtractRailTunnelBridgeInfrastructure(Company *c, TileIndex begin, TileIndex end) {
	UpdateRailTunnelBridgeInfrastructure(c, begin, end, false);
}

void AddRailTunnelBridgeInfrastructure(TileIndex begin, TileIndex end) {
	UpdateRailTunnelBridgeInfrastructure(Company::GetIfValid(GetTileOwner(begin)), begin, end, true);
}

void SubtractRailTunnelBridgeInfrastructure(TileIndex begin, TileIndex end) {
	UpdateRailTunnelBridgeInfrastructure(Company::GetIfValid(GetTileOwner(begin)), begin, end, false);
}

void SetTunnelBridgeSignalStyleExtended(TileIndex t, uint8_t style)
{
	if (IsTunnel(t)) {
		SetTunnelSignalStyle(t, style);
	} else {
		SetBridgeSignalStyle(t, style);
	}
	SetTunnelBridgeCombinedNormalShuntSignalStyle(t, HasBit(_signal_style_masks.combined_normal_shunt, style));
}

/** @copydoc ChangeTileOwnerProc */
static void ChangeTileOwner_TunnelBridge(TileIndex tile, Owner old_owner, Owner new_owner)
{
	const TileIndex other_end = GetOtherTunnelBridgeEnd(tile);
	const TransportType tt = GetTunnelBridgeTransportType(tile);

	if (tt == TransportType::Road && tile < other_end) {
		/* Only execute this for one of the two ends */
		SubtractRoadTunnelBridgeInfrastructure(tile, other_end);

		for (RoadTramType rtt : ROADTRAMTYPES_ALL) {
			/* Update all roadtypes, no matter if they are present */
			if (GetRoadOwner(tile, rtt) == old_owner) {
				SetRoadOwner(tile, rtt, new_owner == INVALID_OWNER ? OWNER_NONE : new_owner);
			}
			if (GetRoadOwner(other_end, rtt) == old_owner) {
				SetRoadOwner(other_end, rtt, new_owner == INVALID_OWNER ? OWNER_NONE : new_owner);
			}
		}

		AddRoadTunnelBridgeInfrastructure(tile, other_end);
	}

	if (!IsTileOwner(tile, old_owner)) return;

	/* Update company infrastructure counts for rail and water as well.
	 * No need to dirty windows here, we'll redraw the whole screen anyway. */

	Company *old = Company::Get(old_owner);
	if (tt == TransportType::Rail && tile < other_end) {
		/* Only execute this for one of the two ends */
		SubtractRailTunnelBridgeInfrastructure(old, tile, other_end);
		if (new_owner != INVALID_OWNER) AddRailTunnelBridgeInfrastructure(Company::Get(new_owner), tile, other_end);
	}
	if (tt == TransportType::Water) {
		/* Set number of pieces to zero if it's the southern tile as we
		 * don't want to update the infrastructure counts twice. */
		const uint num_pieces = tile < other_end ? (GetTunnelBridgeLength(tile, other_end) + 2) * TUNNELBRIDGE_TRACKBIT_FACTOR : 0;
		old->infrastructure.water -= num_pieces;
		if (new_owner != INVALID_OWNER) Company::Get(new_owner)->infrastructure.water += num_pieces;
	}

	if (new_owner != INVALID_OWNER) {
		SetTileOwner(tile, new_owner);
	} else {
		if (tt == TransportType::Rail) {
			/* Since all of our vehicles have been removed, it is safe to remove the rail
			 * bridge / tunnel. */
			[[maybe_unused]] CommandCost ret = Command<Commands::LandscapeClear>::Do({DoCommandFlag::Execute, DoCommandFlag::Bankrupt}, tile);
			assert(ret.Succeeded());
		} else {
			/* In any other case, we can safely reassign the ownership to OWNER_NONE. */
			SetTileOwner(tile, OWNER_NONE);
		}
	}
}

/**
 * Helper to prepare the ground vehicle when entering a bridge. This get called
 * when entering the bridge, at the last frame of travel on the bridge head.
 * Our calling function gets called before UpdateInclination/UpdateZPosition,
 * which normally controls the Z-coordinate. However, in the wormhole of the
 * bridge the vehicle is in a strange state so UpdateInclination does not get
 * called for the wormhole of the bridge and as such the going up/down bits
 * would remain set. As such, this function clears those. In doing so, the call
 * to UpdateInclination will not update the Z-coordinate, so that has to be
 * done here as well.
 * @param gv The ground vehicle entering the bridge.
 */
template <typename T>
static void PrepareToEnterBridge(T *gv)
{
	if (gv->gv_flags.Test(GroundVehicleFlag::GoingUp)) {
		gv->z_pos++;
		gv->gv_flags.Reset(GroundVehicleFlag::GoingUp);
	} else {
		gv->gv_flags.Reset(GroundVehicleFlag::GoingDown);
	}
}

/**
 * Frame when the 'enter tunnel' sound should be played. This is the second
 * frame on a tile, so the sound is played shortly after entering the tunnel
 * tile, while the vehicle is still visible.
 */
static const uint8_t TUNNEL_SOUND_FRAME = 1;

/**
 * Frame when a vehicle should be hidden in a tunnel with a certain direction.
 * This differs per direction, because of visibility / bounding box issues.
 * Note that direction, in this case, is the direction leading into the tunnel.
 * When entering a tunnel, hide the vehicle when it reaches the given frame.
 * When leaving a tunnel, show the vehicle when it is one frame further
 * to the 'outside', i.e. at (TILE_SIZE-1) - (frame) + 1
 */
extern const DiagDirectionIndexArray<uint8_t> _tunnel_visibility_frame{12, 8, 8, 12};

extern const DiagDirectionIndexArray<uint8_t> _tunnel_turnaround_pre_visibility_frame{31, 27, 27, 31};

/** @copydoc VehicleEnterTileProc */
static VehicleEnterTileStates VehicleEnterTile_TunnelBridge(Vehicle *v, TileIndex tile, int x, int y)
{
	/* Direction into the wormhole */
	const DiagDirection dir = GetTunnelBridgeDirection(tile);
	/* New position of the vehicle on the tile */
	int pos = (DiagDirToAxis(dir) == Axis::X ? x - (TileX(tile) * TILE_SIZE) : y - (TileY(tile) * TILE_SIZE));
	/* Number of units moved by the vehicle since entering the tile */
	int frame = (dir == DiagDirection::NE || dir == DiagDirection::NW) ? TILE_SIZE - 1 - pos : pos;

	if (frame > (int) TILE_SIZE || frame < 0) return VehicleEnterTileState::CannotEnter;
	if (frame == TILE_SIZE) {
		TileIndexDiffC offset = TileIndexDiffCByDiagDir(ReverseDiagDir(dir));
		x += offset.x;
		y += offset.y;
	}

	int z = GetSlopePixelZ(x, y, true) - v->z_pos;

	if (abs(z) > 2) return VehicleEnterTileState::CannotEnter;

	if (IsTunnel(tile)) {
		/* Direction of the vehicle */
		if (v->type == VehicleType::Train) {
			Train *t = Train::From(v);
			const DiagDirection vdir = DirToDiagDir(v->GetMovingDirection());

			if (!(t->track & TRACK_BIT_WORMHOLE) && dir == vdir) {
				if (frame == TUNNEL_SOUND_FRAME && t->IsMovingFront()) {
					if (!PlayVehicleSound(t, VehicleSoundEvent::Tunnel) && RailVehInfo(t->engine_type)->engclass == EngineClass::Steam) {
						SndPlayVehicleFx(SND_05_TRAIN_THROUGH_TUNNEL, v);
					}
					return {};
				}
				if (frame == _tunnel_visibility_frame[dir]) {
					t->tile = tile;
					t->track = TRACK_BIT_WORMHOLE;
					if (Tunnel::GetByTile(tile)->is_chunnel) t->gv_flags.Set(GroundVehicleFlag::Chunnel);
					t->vehstatus.Set(VehState::Hidden);
					t->UpdateIsDrawn();
					return VehicleEnterTileState::EnteredWormhole;
				}
			}

			if (dir == ReverseDiagDir(vdir) && frame == (int) (_tunnel_visibility_frame[dir] - 1) && z == 0) {
				/* We're at the tunnel exit ?? */
				if (t->tile != tile && GetOtherTunnelEnd(t->tile) != tile) return {}; // In chunnel
				t->tile = tile;
				t->track = DiagDirToDiagTrackBits(vdir);
				assert(t->track);
				t->vehstatus.Reset(VehState::Hidden);
				t->UpdateIsDrawn();
				return VehicleEnterTileState::EnteredWormhole;
			}
		} else if (v->type == VehicleType::Road) {
			RoadVehicle *rv = RoadVehicle::From(v);
			const DiagDirection vdir = DirToDiagDir(rv->direction);

			/* Enter tunnel? */
			if (rv->state != RVSB_WORMHOLE && dir == vdir) {
				if (frame == _tunnel_visibility_frame[dir]) {
					/* Frame should be equal to the next frame number in the RV's movement */
					assert_msg(frame == rv->frame + 1 || rv->frame == _tunnel_turnaround_pre_visibility_frame[dir],
							"frame: {}, rv->frame: {}, dir: {}, _tunnel_turnaround_pre_visibility_frame[dir]: {}", frame, rv->frame, dir, _tunnel_turnaround_pre_visibility_frame[dir]);
					rv->tile = tile;
					rv->InvalidateImageCache();
					rv->state = RVSB_WORMHOLE;
					if (Tunnel::GetByTile(tile)->is_chunnel) rv->gv_flags.Set(GroundVehicleFlag::Chunnel);
					rv->vehstatus.Set(VehState::Hidden);
					rv->UpdateIsDrawn();
					return VehicleEnterTileState::EnteredWormhole;
				} else {
					return {};
				}
			}

			/* We're at the tunnel exit ?? */
			if (dir == ReverseDiagDir(vdir) && frame == (int) (_tunnel_visibility_frame[dir] - 1) && z == 0) {
				if (rv->tile != tile && GetOtherTunnelEnd(rv->tile) != tile) return {}; // In chunnel
				rv->tile = tile;
				rv->InvalidateImageCache();
				rv->state = DiagDirToDiagTrackdir(vdir);
				rv->frame = TILE_SIZE - (frame + 1);
				rv->vehstatus.Reset(VehState::Hidden);
				rv->UpdateIsDrawn();
				return VehicleEnterTileState::EnteredWormhole;
			}
		}
	} else { // IsBridge(tile)
		if (v->vehstatus.Test(VehState::Hidden)) return {}; // Building bridges between chunnel portals allowed.
		if (v->type != VehicleType::Ship) {
			/* modify speed of vehicle */
			uint16_t spd = GetBridgeSpec(GetBridgeType(tile))->speed;

			if (v->type == VehicleType::Road) spd *= 2;
			Vehicle *first = v->First();
			first->cur_speed = std::min(first->cur_speed, spd);
		}

		const Direction bridge_dir = DiagDirToDir(dir);
		const Direction vdir = v->GetMovingDirection();
		if (vdir == bridge_dir) {
			switch (v->type) {
				case VehicleType::Train: {
					/* Trains enter bridge at the first frame beyond this tile. */
					if (frame != TILE_SIZE) return {};
					Train *t = Train::From(v);
					t->track = TRACK_BIT_WORMHOLE;
					t->First()->flags.Set(VehicleRailFlag::ConsistSpeedReduction);

					/* Do not call PrepareToEnterBridge because that also increments z_pos if
					 * GroundVehicleFlag::GoingUp is set.
					 * That is not required because this is occurring at frame == TILE_SIZE,
					 * instead at TILE_SIZE - 1 */
					t->gv_flags.Reset(GroundVehicleFlag::GoingUp);
					t->gv_flags.Reset(GroundVehicleFlag::GoingDown);
					break;
				}

				case VehicleType::Road: {
					/* Non-train vehicles enter bridge at the last frame inside this tile. */
					if (frame != TILE_SIZE - 1) return {};
					RoadVehicle *rv = RoadVehicle::From(v);
					if (IsRoadCustomBridgeHeadTile(tile)) {
						RoadBits bits = ROAD_NONE;
						if (HasRoadTypeRoad(tile) && rv->compatible_roadtypes.Test(GetRoadTypeRoad(tile))) bits |= GetCustomBridgeHeadRoadBits(tile, RoadTramType::Road);
						if (HasRoadTypeTram(tile) && rv->compatible_roadtypes.Test(GetRoadTypeTram(tile))) bits |= GetCustomBridgeHeadRoadBits(tile, RoadTramType::Tram);
						if (!bits.Any(DiagDirToRoadBits(GetTunnelBridgeDirection(tile)))) return {};
					}
					rv->InvalidateImageCache();
					rv->state = RVSB_WORMHOLE;
					PrepareToEnterBridge(rv);
					break;
				}

				case VehicleType::Ship:
					/* Non-train vehicles enter bridge at the last frame inside this tile. */
					if (frame != TILE_SIZE - 1) return {};
					Ship::From(v)->state = TRACK_BIT_WORMHOLE;
					break;

				default: NOT_REACHED();
			}
			return VehicleEnterTileState::EnteredWormhole;
		} else if (vdir == ReverseDir(bridge_dir)) {
			switch (v->type) {
				case VehicleType::Train: {
					Train *t = Train::From(v);
					if (t->track & TRACK_BIT_WORMHOLE) {
						if (IsRailCustomBridgeHeadTile(tile)) {
							return VehicleEnterTileState::EnteredWormhole;
						} else {
							v->tile = tile;
							t->track = DiagDirToDiagTrackBits(DirToDiagDir(vdir));
						}
						return VehicleEnterTileState::EnteredWormhole;
					}
					break;
				}

				case VehicleType::Road: {
					v->tile = tile;
					RoadVehicle *rv = RoadVehicle::From(v);
					if (rv->state == RVSB_WORMHOLE) {
						rv->InvalidateImageCache();
						rv->state = DiagDirToDiagTrackdir(DirToDiagDir(vdir));
						rv->frame = 0;
						return VehicleEnterTileState::EnteredWormhole;
					}
					break;
				}

				case VehicleType::Ship: {
					v->tile = tile;
					Ship *ship = Ship::From(v);
					if (ship->state == TRACK_BIT_WORMHOLE) {
						ship->state = DiagDirToDiagTrackBits(DirToDiagDir(vdir));
						return VehicleEnterTileState::EnteredWormhole;
					}
					break;
				}

				default: NOT_REACHED();
			}
		} else if (v->type == VehicleType::Train && IsRailCustomBridgeHeadTile(tile)) {
			DirDiff dir_diff = DirDifference(vdir, bridge_dir);
			DirDiff reverse_dir_diff = DirDifference(vdir, ReverseDir(bridge_dir));

			if (dir_diff == DirDiff::Right45 || dir_diff == DirDiff::Left45) {
				if (frame != TILE_SIZE) return {};

				Train *t = Train::From(v);
				TileIndex other = GetOtherTunnelBridgeEnd(tile);
				if (GetTunnelBridgeLength(tile, other) == 0 && IsRailCustomBridgeHead(other))  {
					t->track |= TRACK_BIT_WORMHOLE;
				} else {
					t->SetMovingDirection(bridge_dir);
					t->track = TRACK_BIT_WORMHOLE;
				}
				t->First()->flags.Set(VehicleRailFlag::ConsistSpeedReduction);
				t->gv_flags.Reset(GroundVehicleFlag::GoingUp);
				t->gv_flags.Reset(GroundVehicleFlag::GoingDown);
				return VehicleEnterTileState::EnteredWormhole;
			}
			if (reverse_dir_diff == DirDiff::Right45 || reverse_dir_diff == DirDiff::Left45) {
				Train *t = Train::From(v);
				if (t->track & TRACK_BIT_WORMHOLE) return VehicleEnterTileState::EnteredWormhole;
			}
		}
	}
	return {};
}

/** @copydoc TerraformTileProc */
static CommandCost TerraformTile_TunnelBridge(TileIndex tile, DoCommandFlags flags, int z_new, Slope tileh_new)
{
	if (_settings_game.construction.build_on_slopes && AutoslopeEnabled() && IsBridge(tile) && GetTunnelBridgeTransportType(tile) != TransportType::Water) {
		DiagDirection direction = GetTunnelBridgeDirection(tile);
		Axis axis = DiagDirToAxis(direction);
		CommandCost res;
		auto [tileh_old, z_old] = GetTileSlopeZ(tile);

		if (IsRoadCustomBridgeHeadTile(tile)) {
			const RoadBits pieces = GetCustomBridgeHeadAllRoadBits(tile);
			const RoadBits entrance_piece = DiagDirToRoadBits(direction);

			/* Steep slopes behave the same as slopes with one corner raised. */
			const Slope normalised_tileh_new = IsSteepSlope(tileh_new) ? SlopeWithOneCornerRaised(GetHighestSlopeCorner(tileh_new)) : tileh_new;

			if ((_invalid_tileh_slopes_road[0][normalised_tileh_new & SLOPE_ELEVATED] & (pieces & ~entrance_piece)) != ROAD_NONE) {
				return Command<Commands::LandscapeClear>::Do(flags, tile);
			}
		}
		if (IsRailCustomBridgeHeadTile(tile)) {
			extern bool IsValidFlatRailBridgeHeadTrackBits(Slope normalised_slope, DiagDirection bridge_direction, TrackBits tracks);

			/* Steep slopes behave the same as slopes with one corner raised. */
			const Slope normalised_tileh_new = IsSteepSlope(tileh_new) ? SlopeWithOneCornerRaised(GetHighestSlopeCorner(tileh_new)) : tileh_new;

			if (!IsValidFlatRailBridgeHeadTrackBits(normalised_tileh_new, direction, GetCustomBridgeHeadTrackBits(tile))) {
				return Command<Commands::LandscapeClear>::Do(flags, tile);
			}
		}

		/* Check if new slope is valid for bridges in general (so we can safely call GetBridgeFoundation()) */
		if ((direction == DiagDirection::NW) || (direction == DiagDirection::NE)) {
			CheckBridgeSlope(BRIDGE_PIECE_SOUTH, axis, tileh_old, z_old);
			res = CheckBridgeSlope(BRIDGE_PIECE_SOUTH, axis, tileh_new, z_new);
		} else {
			CheckBridgeSlope(BRIDGE_PIECE_NORTH, axis, tileh_old, z_old);
			res = CheckBridgeSlope(BRIDGE_PIECE_NORTH, axis, tileh_new, z_new);
		}

		/* Surface slope is valid and remains unchanged? */
		if (res.Succeeded() && (z_old == z_new) && (tileh_old == tileh_new)) return CommandCost(ExpensesType::Construction, _price[Price::BuildFoundation]);
	}

	return Command<Commands::LandscapeClear>::Do(flags, tile);
}

/** TileTypeProcs definitions for TileType::TunnelBridge tiles. */
extern const TileTypeProcs _tile_type_tunnelbridge_procs = {
	.draw_tile_proc = DrawTile_TunnelBridge,
	.get_slope_pixel_z_proc = GetSlopePixelZ_TunnelBridge,
	.clear_tile_proc = ClearTile_TunnelBridge,
	.get_tile_desc_proc = GetTileDesc_TunnelBridge,
	.get_tile_track_status_proc = GetTileTrackStatus_TunnelBridge,
	.click_tile_proc = ClickTile_TunnelBridge,
	.tile_loop_proc = TileLoop_TunnelBridge,
	.change_tile_owner_proc = ChangeTileOwner_TunnelBridge,
	.vehicle_enter_tile_proc = VehicleEnterTile_TunnelBridge,
	.get_foundation_proc = GetFoundation_TunnelBridge,
	.terraform_tile_proc = TerraformTile_TunnelBridge,
};
