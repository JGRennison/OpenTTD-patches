/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_cmd.cpp Handling of companies offering infrastructure for sale to other companies. */

#include "stdafx.h"
#include "infrastructure_sale_cmd.h"
#include "infrastructure_sale_func.h"
#include "airport.h"
#include "autoreplace_base.h"
#include "autoreplace_func.h"
#include "bridge.h"
#include "bridge_map.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "company_gui.h"
#include "depot_base.h"
#include "depot_map.h"
#include "error.h"
#include "group.h"
#include "infrastructure_func.h"
#include "landscape.h"
#include "news_func.h"
#include "order_backup.h"
#include "order_base.h"
#include "order_dest_func.h"
#include "order_func.h"
#include "pbs.h"
#include "rail.h"
#include "rail_map.h"
#include "road.h"
#include "road_layout_func.h"
#include "road_map.h"
#include "signal_func.h"
#include "station_base.h"
#include "station_map.h"
#include "strings_func.h"
#include "tbtr_template_vehicle.h"
#include "tile_cmd.h"
#include "tracerestrict.h"
#include "train.h"
#include "tunnelbridge.h"
#include "tunnelbridge_map.h"
#include "vehicle_base.h"
#include "vehicle_func.h"
#include "vehicle_gui.h"
#include "vehiclelist.h"
#include "viewport_func.h"
#include "water_map.h"
#include "waypoint_base.h"
#include "window_func.h"
#include "core/backup_type.hpp"
#include "core/checksum_func.hpp"
#include "network/network.h"
#include "pathfinder/yapf/yapf_cache.h"

#include <map>
#include <set>

#include "table/strings.h"

#include "safeguards.h"

/** Number of ticks in a minute of real time, multiplayer games always run at normal speed. */
static constexpr uint32_t AUCTION_TICKS_PER_MINUTE = 60 * 1000 / MILLISECONDS_PER_TICK;
static_assert(MAX_AUCTION_MINUTES * AUCTION_TICKS_PER_MINUTE <= UINT16_MAX);

/** Minimum number of ticks remaining after each bid, so that the other companies have time to respond. */
static constexpr uint16_t INFRASTRUCTURE_SALE_BID_TIMEOUT = 20 * TICKS_PER_SECOND;

/** The outstanding offer of each company. */
static std::array<InfrastructureSaleOffer, MAX_COMPANIES> _infrastructure_sale_offers;

/**
 * Get the infrastructure sale offer slot of a company.
 * @param seller The company making the offer.
 * @return The offer, this may be inactive.
 */
InfrastructureSaleOffer &GetInfrastructureSaleOffer(CompanyID seller)
{
	return _infrastructure_sale_offers[seller.base()];
}

/** Remove all offers, without returning any bids. This is for when the game is being reset. */
void ClearInfrastructureSaleOffers()
{
	_infrastructure_sale_offers.fill({});
}

/**
 * Return the highest bid of an auction to the company which made it.
 * @param offer The auction.
 */
static void ReturnInfrastructureSaleBid(InfrastructureSaleOffer &offer)
{
	if (!offer.HasBid()) return;
	SubtractMoneyFromCompany(offer.bidder, CommandCost(ExpensesType::Other, -offer.bid));
	offer.bidder = CompanyID::Invalid();
	offer.bid = 0;
}

/**
 * Update the buttons which start or show the auction of a company.
 * @param seller The company.
 */
static void SetAuctionButtonsDirty(CompanyID seller)
{
	SetWindowDirty(WindowClass::CompanyInfrastructure, seller);
	InvalidateWindowData(WindowClass::ActiveAuctions, 0);
}

/**
 * Remove the auction of a company, and update the windows which show it.
 * @param seller The company which started the auction.
 */
static void RemoveInfrastructureSaleOffer(CompanyID seller)
{
	GetInfrastructureSaleOffer(seller) = {};
	CloseWindowById(WindowClass::BuyInfrastructure, seller);
	SetAuctionButtonsDirty(seller);
}

/**
 * Remove a company which is being deleted or taken over from all infrastructure sales.
 * @param company The company.
 */
void RemoveCompanyFromInfrastructureSales(CompanyID company)
{
	ReturnInfrastructureSaleBid(GetInfrastructureSaleOffer(company));
	RemoveInfrastructureSaleOffer(company);

	for (InfrastructureSaleOffer &offer : _infrastructure_sale_offers) {
		if (offer.bidder != company) continue;

		/* Restart the auction without any bids, with enough time for the others to bid again. */
		ReturnInfrastructureSaleBid(offer);
		offer.timeout = std::max(offer.timeout, INFRASTRUCTURE_SALE_BID_TIMEOUT);
	}
	InvalidateWindowClassesData(WindowClass::BuyInfrastructure);
}

/**
 * Get the types of vehicle which use a type of infrastructure and need infrastructure sharing to do so when it is owned by another company.
 * @param type The type of infrastructure.
 * @return The types of vehicle, this is empty if the infrastructure can always be used by all companies.
 */
InfrastructureSaleVehicleTypes GetInfrastructureSaleVehicleTypes(InfrastructureSaleType type)
{
	switch (type) {
		case InfrastructureSaleType::Track:
		case InfrastructureSaleType::RailDepot:
		case InfrastructureSaleType::RailStation:
			return VehicleType::Train;

		case InfrastructureSaleType::Waypoint:
			return {VehicleType::Train, VehicleType::Road};

		case InfrastructureSaleType::RoadDepot:
		case InfrastructureSaleType::BusStation:
		case InfrastructureSaleType::LorryStation:
			return VehicleType::Road;

		case InfrastructureSaleType::ShipDepot:
		case InfrastructureSaleType::Dock:
			return VehicleType::Ship;

		case InfrastructureSaleType::Airport:
			return VehicleType::Aircraft;

		case InfrastructureSaleType::Road:
		case InfrastructureSaleType::Canal:
			return {};

		default: NOT_REACHED();
	}
}

/**
 * Can these types of infrastructure currently be sold?
 * Infrastructure sharing must be enabled, so that the vehicles of the seller can continue to use what was sold.
 * @param types The types of infrastructure.
 * @return True if all of the types can be sold.
 */
bool IsInfrastructureSaleAllowed(InfrastructureSaleTypes types)
{
	for (InfrastructureSaleType type : types.IterateSetBits()) {
		const InfrastructureSaleVehicleTypes vehicle_types = GetInfrastructureSaleVehicleTypes(type);
		if (vehicle_types.None()) continue;

		bool allowed = false;
		for (VehicleType vt : vehicle_types.IterateSetBits()) {
			if (IsInfrastructureSharingEnabled(vt)) allowed = true;
		}
		if (!allowed) return false;
	}
	return true;
}

/** An area of infrastructure being sold by a company. */
class InfrastructureSaleArea {
	const Owner owner;                   ///< The company selling the infrastructure.
	const InfrastructureSaleTileArea ta; ///< The area being sold.
	const InfrastructureSaleTypes types; ///< The types of infrastructure being sold.
	std::map<StationID, bool> stations;  ///< Cache of whether each station/waypoint can be sold.

	bool OwnsAnyRoad(TileIndex tile) const
	{
		for (RoadTramType rtt : ROADTRAMTYPES_ALL) {
			if (HasTileRoadType(tile, rtt) && GetRoadOwner(tile, rtt) == this->owner) return true;
		}
		return false;
	}

	/**
	 * Get the type of infrastructure of a station tile.
	 * @param tile The station tile.
	 * @return The type, or InfrastructureSaleType::End if it can't be sold.
	 */
	static InfrastructureSaleType GetStationTileSaleType(TileIndex tile)
	{
		switch (GetStationType(tile)) {
			case StationType::Rail: return InfrastructureSaleType::RailStation;
			case StationType::RailWaypoint: return InfrastructureSaleType::Waypoint;
			case StationType::RoadWaypoint: return InfrastructureSaleType::Waypoint;
			case StationType::Bus: return InfrastructureSaleType::BusStation;
			case StationType::Truck: return InfrastructureSaleType::LorryStation;
			case StationType::Dock: return InfrastructureSaleType::Dock;
			case StationType::Airport: return InfrastructureSaleType::Airport;
			default: return InfrastructureSaleType::End;
		}
	}

	/**
	 * Can this station or waypoint be sold?
	 * Stations have a single owner, so these can only be sold when all tiles are in the area and all types which it has are being sold.
	 * @param st The station.
	 * @return True if the station can be sold.
	 */
	bool CanSellStation(const BaseStation *st)
	{
		auto [iter, inserted] = this->stations.try_emplace(st->index, false);
		if (!inserted) return iter->second;
		if (st->owner != this->owner) return false;

		for (TileIndex tile : st->spread) {
			if (!IsTileType(tile, TileType::Station) || GetStationIndex(tile) != st->index) continue;
			const InfrastructureSaleType type = GetStationTileSaleType(tile);
			if (type == InfrastructureSaleType::End || !this->types.Test(type) || !this->ta.Contains(tile)) return false;
			/* Waypoints are a single type, but may be for either trains or road vehicles. */
			if (IsRailWaypoint(tile) && !IsInfrastructureSharingEnabled(VehicleType::Train)) return false;
			if (IsRoadWaypoint(tile) && !IsInfrastructureSharingEnabled(VehicleType::Road)) return false;
		}
		iter->second = true;
		return true;
	}

	/**
	 * Get the types of infrastructure on a tile which can be sold, ignoring which types were selected.
	 * @param tile The tile.
	 * @return The types.
	 */
	InfrastructureSaleTypes GetAllTypesOnTile(TileIndex tile)
	{
		/* These never belong to a company, and houses and industries don't have a tile owner at all. */
		if (IsTileType(tile, TileType::House) || IsTileType(tile, TileType::Industry) || IsTileType(tile, TileType::Void)) return {};

		const bool is_owner = IsTileOwner(tile, this->owner);

		switch (GetTileType(tile)) {
			case TileType::Railway:
				if (!is_owner) return {};
				return IsRailDepot(tile) ? InfrastructureSaleType::RailDepot : InfrastructureSaleType::Track;

			case TileType::Road: {
				if (IsRoadDepot(tile)) return is_owner ? InfrastructureSaleTypes{InfrastructureSaleType::RoadDepot} : InfrastructureSaleTypes{};
				InfrastructureSaleTypes result;
				if (IsLevelCrossing(tile) && is_owner) result.Set(InfrastructureSaleType::Track);
				if (this->OwnsAnyRoad(tile)) result.Set(InfrastructureSaleType::Road);
				return result;
			}

			case TileType::TunnelBridge: {
				const TileIndex other_end = GetOtherTunnelBridgeEnd(tile);
				if (!this->ta.Contains(other_end)) return {};
				switch (GetTunnelBridgeTransportType(tile)) {
					case TransportType::Rail:
						return is_owner ? InfrastructureSaleTypes{InfrastructureSaleType::Track} : InfrastructureSaleTypes{};
					case TransportType::Road:
						return (is_owner || this->OwnsAnyRoad(tile) || this->OwnsAnyRoad(other_end)) ? InfrastructureSaleTypes{InfrastructureSaleType::Road} : InfrastructureSaleTypes{};
					case TransportType::Water:
						return is_owner ? InfrastructureSaleTypes{InfrastructureSaleType::Canal} : InfrastructureSaleTypes{};
					default:
						return {};
				}
			}

			case TileType::Station: {
				/* Buoys have no owner, but may be on a canal. */
				if (IsBuoy(tile)) return is_owner ? InfrastructureSaleTypes{InfrastructureSaleType::Canal} : InfrastructureSaleTypes{};
				const BaseStation *st = BaseStation::GetByTile(tile);
				if (this->CanSellStation(st)) return GetStationTileSaleType(tile);
				/* Road stop of another company, on road owned by this company. */
				if (IsAnyRoadStop(tile) && !is_owner && this->OwnsAnyRoad(tile)) return InfrastructureSaleType::Road;
				return {};
			}

			case TileType::Water:
				if (!is_owner) return {};
				if (IsShipDepot(tile)) {
					return this->ta.Contains(GetOtherShipDepotTile(tile)) ? InfrastructureSaleTypes{InfrastructureSaleType::ShipDepot} : InfrastructureSaleTypes{};
				}
				if (IsLock(tile)) {
					const TileIndexDiff delta = TileOffsByDiagDir(GetLockDirection(tile));
					TileIndex middle = tile;
					if (GetLockPart(tile) == LockPart::Lower) middle += delta;
					if (GetLockPart(tile) == LockPart::Upper) middle -= delta;
					const bool whole = this->ta.Contains(middle) && this->ta.Contains(middle - delta) && this->ta.Contains(middle + delta);
					return whole ? InfrastructureSaleTypes{InfrastructureSaleType::Canal} : InfrastructureSaleTypes{};
				}
				return IsCanal(tile) ? InfrastructureSaleTypes{InfrastructureSaleType::Canal} : InfrastructureSaleTypes{};

			default:
				return {};
		}
	}

public:
	InfrastructureSaleArea(Owner owner, const InfrastructureSaleTileArea &ta, InfrastructureSaleTypes types) : owner(owner), ta(ta), types(types) {}

	/** A tile with something to sell. */
	struct Item {
		TileIndex tile;                ///< The tile.
		InfrastructureSaleTypes types; ///< What is being sold on this tile.
	};

	/**
	 * Get all tiles with something to sell.
	 * @return The tiles, in a consistent order.
	 */
	std::vector<Item> GetItems()
	{
		std::vector<Item> items;
		for (OrthogonalOrDiagonalTileIterator iter = this->ta.Iterate(); *iter != INVALID_TILE; ++iter) {
			const TileIndex tile = *iter;
			const InfrastructureSaleTypes tile_types = this->GetAllTypesOnTile(tile) & this->types;
			if (tile_types.Any()) items.push_back({tile, tile_types});
		}
		return items;
	}
};

/**
 * Get the amount, value and layout of the infrastructure in an area which can be sold.
 * @param owner The company selling the infrastructure.
 * @param ta The area being sold.
 * @param types The types of infrastructure being sold.
 * @return The survey.
 */
InfrastructureSaleSurvey SurveyInfrastructureForSale(Owner owner, const InfrastructureSaleTileArea &ta, InfrastructureSaleTypes types)
{
	InfrastructureSaleSurvey survey;
	SimpleChecksum64 layout;

	auto add = [&](InfrastructureSaleType type, uint32_t count, Money value) {
		survey.counts[to_underlying(type)] += count;
		survey.value += value;
	};

	/* Add the road types on a tile which are owned by the seller. Road and tram track on the same tile are only counted once. */
	auto add_road = [&](TileIndex tile, uint32_t tiles, auto get_pieces) {
		bool any = false;
		for (RoadTramType rtt : ROADTRAMTYPES_ALL) {
			if (!HasTileRoadType(tile, rtt) || GetRoadOwner(tile, rtt) != owner) continue;
			const RoadType rt = GetRoadType(tile, rtt);
			const uint pieces = get_pieces(rtt);
			layout.Update(rt);
			layout.Update(pieces);
			survey.value += RoadBuildCost(rt) * pieces;
			if (pieces > 0) any = true;
		}
		if (any) add(InfrastructureSaleType::Road, tiles, 0);
	};

	auto add_tunnel_bridge = [&](TileIndex tile, TileIndex other_end, uint length) {
		if (GetTunnelBridgeTransportType(tile) == TransportType::Water) {
			survey.value += _price[Price::BuildAqueduct] * length;
		} else if (IsBridge(tile)) {
			survey.value += (int64_t)CalcBridgeLenCostFactor(length) * _price[Price::BuildBridge] * GetBridgeSpec(GetBridgeType(tile))->price >> 8;
		} else {
			survey.value += _price[Price::BuildTunnel] * length;
		}
		layout.Update(other_end.base());
		if (IsBridge(tile) && GetTunnelBridgeTransportType(tile) != TransportType::Water) layout.Update(GetBridgeType(tile));
	};

	for (const auto &[tile, tile_types] : InfrastructureSaleArea(owner, ta, types).GetItems()) {
		layout.Update(tile.base());
		layout.Update(to_underlying(GetTileType(tile)));
		layout.Update(tile_types.base());
		survey.types.Set(tile_types);

		switch (GetTileType(tile)) {
			case TileType::Railway: {
				const RailType rt = GetRailType(tile);
				layout.Update(rt);
				if (IsRailDepot(tile)) {
					layout.Update(GetDepotIndex(tile).base());
					add(InfrastructureSaleType::RailDepot, 1, _price[Price::BuildDepotTrain] + RailBuildCost(rt));
					break;
				}
				const TrackBits bits = GetTrackBits(tile);
				layout.Update(bits);
				if (bits == TRACK_BIT_HORZ || bits == TRACK_BIT_VERT) {
					const RailType secondary_rt = GetSecondaryRailType(tile);
					layout.Update(secondary_rt);
					add(InfrastructureSaleType::Track, 1, RailBuildCost(rt) + RailBuildCost(secondary_rt));
				} else {
					add(InfrastructureSaleType::Track, 1, RailBuildCost(rt) * CountBits(bits));
				}
				if (HasSignals(tile)) {
					layout.Update(GetPresentSignals(tile));
					survey.value += _price[Price::BuildSignals] * CountBits(GetPresentSignals(tile));
				}
				break;
			}

			case TileType::Road:
				if (IsRoadDepot(tile)) {
					layout.Update(GetDepotIndex(tile).base());
					add(InfrastructureSaleType::RoadDepot, 1, _price[Price::BuildDepotRoad]);
					break;
				}
				if (tile_types.Test(InfrastructureSaleType::Track)) {
					layout.Update(GetRailType(tile));
					layout.Update(GetCrossingRailTrack(tile));
					add(InfrastructureSaleType::Track, 1, RailBuildCost(GetRailType(tile)));
				}
				if (tile_types.Test(InfrastructureSaleType::Road)) {
					add_road(tile, 1, [&](RoadTramType rtt) -> uint { return IsLevelCrossing(tile) ? 2 : CountBits(GetRoadBits(tile, rtt)); });
				}
				break;

			case TileType::TunnelBridge: {
				const TransportType tt = GetTunnelBridgeTransportType(tile);
				layout.Update(to_underlying(tt));
				if (tt == TransportType::Rail) {
					layout.Update(GetRailType(tile));
					layout.Update(GetTunnelBridgeTrackBits(tile));
				}

				/* Only count the length for one of the two ends. */
				const TileIndex other_end = GetOtherTunnelBridgeEnd(tile);
				if (tile > other_end) break;
				const uint length = GetTunnelBridgeLength(tile, other_end) + 2;
				/* Only include the structure itself in the price if that is being sold, and not only the road on it. */
				if (IsTileOwner(tile, owner)) add_tunnel_bridge(tile, other_end, length);
				switch (tt) {
					case TransportType::Rail:
						add(InfrastructureSaleType::Track, length, RailBuildCost(GetRailType(tile)) * length);
						break;
					case TransportType::Road:
						add_road(tile, length, [&](RoadTramType) -> uint { return length * 2; });
						break;
					case TransportType::Water:
						add(InfrastructureSaleType::Canal, length, 0);
						break;
					default: NOT_REACHED();
				}
				break;
			}

			case TileType::Station: {
				layout.Update(GetStationIndex(tile).base());
				layout.Update(to_underlying(GetStationType(tile)));
				if (tile_types.Test(InfrastructureSaleType::Road)) {
					add_road(tile, 1, [](RoadTramType) -> uint { return 2; });
					break;
				}
				if (HasStationRail(tile)) {
					layout.Update(GetRailType(tile));
					survey.value += RailBuildCost(GetRailType(tile));
				}
				switch (GetStationType(tile)) {
					case StationType::Rail: add(InfrastructureSaleType::RailStation, 1, _price[Price::BuildStationRail]); break;
					case StationType::RailWaypoint: add(InfrastructureSaleType::Waypoint, 1, _price[Price::BuildWaypointRail]); break;
					case StationType::RoadWaypoint: add(InfrastructureSaleType::Waypoint, 1, _price[Price::BuildStationBus]); break;
					case StationType::Bus: add(InfrastructureSaleType::BusStation, 1, _price[Price::BuildStationBus]); break;
					case StationType::Truck: add(InfrastructureSaleType::LorryStation, 1, _price[Price::BuildStationTruck]); break;
					case StationType::Buoy: add(InfrastructureSaleType::Canal, 1, _price[Price::BuildCanal]); break;
					case StationType::Dock:
						/* Docks have two tiles, only include the price once. */
						add(InfrastructureSaleType::Dock, 1, IsDockWaterPart(tile) ? Money{0} : _price[Price::BuildStationDock]);
						break;
					case StationType::Airport:
						add(InfrastructureSaleType::Airport, 1, _price[Price::BuildStationAirport]);
						break;
					default: NOT_REACHED();
				}
				break;
			}

			case TileType::Water:
				if (IsShipDepot(tile)) {
					/* Ship depots have two tiles, only include the price once. */
					layout.Update(GetDepotIndex(tile).base());
					add(InfrastructureSaleType::ShipDepot, 1, tile < GetOtherShipDepotTile(tile) ? _price[Price::BuildDepotShip] : Money{0});
				} else if (IsLock(tile)) {
					layout.Update(to_underlying(GetLockPart(tile)));
					add(InfrastructureSaleType::Canal, 1, GetLockPart(tile) == LockPart::Middle ? _price[Price::BuildLock] : Money{0});
				} else {
					add(InfrastructureSaleType::Canal, 1, _price[Price::BuildCanal]);
				}
				break;

			default: NOT_REACHED();
		}
	}

	survey.layout = layout.state;
	survey.value = std::max(survey.value, Money{1});
	return survey;
}

/**
 * Transfer infrastructure from one company to another.
 * This is the equivalent of #ChangeOwnershipOfCompanyItems for only part of the company's infrastructure.
 * @param items The infrastructure being sold.
 * @param old_owner The company selling the infrastructure.
 * @param new_owner The company buying the infrastructure.
 */
static void TransferInfrastructure(const std::vector<InfrastructureSaleArea::Item> &items, CompanyID old_owner, CompanyID new_owner)
{
	/* Programmable signals may only depend on signals of the same owner, and routing restrictions may refer to the
	 * slots and counters of the seller, so these can't be sold. Remove these before changing the owner of any tile. */
	for (const auto &[tile, tile_types] : items) {
		if (!tile_types.Test(InfrastructureSaleType::Track)) continue;

		if (IsTileType(tile, TileType::Railway) && HasSignals(tile)) {
			for (Track track : SetTrackBitIterator(GetTrackBits(tile))) {
				if (!HasSignalOnTrack(tile, track)) continue;
				CheckRemoveSignal(tile, track);
				TraceRestrictNotifySignalRemoval(tile, track);
			}
		} else if (IsTunnelBridgeWithSignalSimulation(tile)) {
			TraceRestrictNotifySignalRemoval(tile, FindFirstTrack(GetAcrossTunnelBridgeTrackBits(tile)));
		}
	}

	Company *seller = Company::Get(old_owner);
	Company *buyer = Company::Get(new_owner);
	std::set<StationID> stations;

	for (const auto &[tile, tile_types] : items) {
		if (IsLevelCrossingTile(tile)) {
			/* Don't use ChangeTileOwner here, as the road and rail are sold separately. */
			if (tile_types.Test(InfrastructureSaleType::Track)) {
				const RailType rt = GetRailType(tile);
				seller->infrastructure.rail[rt] -= LEVELCROSSING_TRACKBIT_FACTOR;
				buyer->infrastructure.rail[rt] += LEVELCROSSING_TRACKBIT_FACTOR;
				SetTileOwner(tile, new_owner);
			}
			if (tile_types.Test(InfrastructureSaleType::Road)) {
				for (RoadTramType rtt : ROADTRAMTYPES_ALL) {
					if (!HasTileRoadType(tile, rtt) || GetRoadOwner(tile, rtt) != old_owner) continue;
					const RoadType rt = GetRoadType(tile, rtt);
					seller->infrastructure.road[rt] -= 2;
					buyer->infrastructure.road[rt] += 2;
					SetRoadOwner(tile, rtt, new_owner);
				}
			}
			continue;
		}

		if (IsTileType(tile, TileType::Station) && !IsBuoy(tile) && !tile_types.Test(InfrastructureSaleType::Road)) {
			stations.insert(GetStationIndex(tile));
		} else if (IsDepotTile(tile)) {
			OrderBackup::RemoveOrder(OT_GOTO_DEPOT, GetDepotIndex(tile), false);
			CloseWindowById(WindowClass::VehicleDepot, tile.base());
		}
		ChangeTileOwner(tile, old_owner, new_owner);
	}

	for (StationID id : stations) {
		BaseStation *st = BaseStation::Get(id);
		st->owner = new_owner;
		if (st->facilities.Test(StationFacility::Airport)) {
			seller->infrastructure.airport--;
			buyer->infrastructure.airport++;
			OrderBackup::RemoveOrder(OT_GOTO_DEPOT, id, true);
			for (uint i = 0; i < Station::From(st)->airport.GetNumHangars(); i++) {
				CloseWindowById(WindowClass::VehicleDepot, Station::From(st)->airport.GetHangarTile(i).base());
			}
		}
		OrderBackup::RemoveOrder(OT_GOTO_STATION, id, false);
		OrderBackup::RemoveOrder(OT_GOTO_WAYPOINT, id, false);
		CloseWindowById(WindowClass::StationView, id);
		CloseWindowById(WindowClass::WaypointView, id);
		st->UpdateVirtCoord();
	}

	/* Signal blocks may have been split or joined, for both companies. */
	UpdateAllBlockSignals();
	YapfNotifyTrackLayoutChange(INVALID_TILE, INVALID_TRACK);
	NotifyRoadLayoutChanged();

	if (!stations.empty()) InvalidateWindowClassesData(WindowClass::StationList, 0);
	DirtyAllCompanyInfrastructureWindows();
	MarkWholeScreenDirty();
	MarkAllViewportMapLandscapesDirty();
}

/**
 * Call a function for each vehicle in a group or its subgroups. Virtual trains are not included.
 * @param owner The owner of the group.
 * @param g The group.
 * @param func The function to call, with the first part of each vehicle.
 */
template <typename F>
static void IterateVehiclesInGroup(CompanyID owner, const Group *g, F func)
{
	for (Vehicle *v : Vehicle::IterateTypeFrontOnly(g->vehicle_type)) {
		if (v->owner != owner || !v->IsPrimaryVehicle() || HasBit(v->subtype, GVSF_VIRTUAL)) continue;
		if (GroupIsInGroup(v->group_id, g->index)) func(v);
	}
}

/**
 * Get a summary of the vehicles in a group, including its subgroups.
 * @param owner The company which must own the group.
 * @param group The group.
 * @return The summary, this has a count of 0 if there is nothing to sell.
 */
VehicleSaleSurvey SurveyVehiclesForSale(CompanyID owner, GroupID group)
{
	VehicleSaleSurvey survey;
	const Group *g = Group::GetIfValid(group);
	if (g == nullptr || g->owner != owner) return survey;

	SimpleChecksum64 layout;
	layout.Update(group.base());
	IterateVehiclesInGroup(owner, g, [&](const Vehicle *v) {
		survey.count++;
		layout.Update(v->group_id.base());
		for (const Vehicle *u = v; u != nullptr; u = u->Next()) {
			layout.Update(u->index.base());
			layout.Update(u->engine_type.base());
			survey.value += u->value;
		}
	});
	survey.layout = layout.state;
	return survey;
}

/**
 * Get the vehicles in a group which can be sold, including those in its subgroups.
 * @param owner The company selling the vehicles.
 * @param group The group.
 * @return The vehicles, sorted by unit number.
 */
std::vector<VehicleID> GetVehiclesForSale(CompanyID owner, GroupID group)
{
	std::vector<VehicleID> vehicles;
	const Group *g = Group::GetIfValid(group);
	if (g == nullptr || g->owner != owner) return vehicles;

	IterateVehiclesInGroup(owner, g, [&](const Vehicle *v) { vehicles.push_back(v->index); });
	std::ranges::sort(vehicles, {}, [](VehicleID id) { return std::pair(Vehicle::Get(id)->unitnumber, id); });
	return vehicles;
}

/**
 * Check whether a company can receive the vehicles in a group.
 * @param company The company which would receive the vehicles.
 * @param seller The current owner of the vehicles.
 * @param group The group.
 * @return Success, or an error if the company would have too many vehicles.
 */
static CommandCost CheckCompanyCanReceiveVehicles(CompanyID company, CompanyID seller, GroupID group)
{
	uint max_vehicles;
	const VehicleType vt = Group::Get(group)->vehicle_type;
	switch (vt) {
		case VehicleType::Train:    max_vehicles = _settings_game.vehicle.max_trains;   break;
		case VehicleType::Road:     max_vehicles = _settings_game.vehicle.max_roadveh;  break;
		case VehicleType::Ship:     max_vehicles = _settings_game.vehicle.max_ships;    break;
		case VehicleType::Aircraft: max_vehicles = _settings_game.vehicle.max_aircraft; break;
		default: NOT_REACHED();
	}

	const uint count = SurveyVehiclesForSale(seller, group).count;
	if (Company::Get(company)->group_all[vt].num_vehicle + count > max_vehicles) return CommandCost(STR_ERROR_TOO_MANY_VEHICLES_IN_GAME);

	/* Each vehicle needs at most one new order list. */
	if (!OrderList::CanAllocateItem(count)) return CommandCost(STR_ERROR_NO_MORE_SPACE_FOR_ORDERS);
	return CommandCost();
}

/**
 * Transfer a group of vehicles, including its subgroups, from one company to another.
 * @param group The group.
 * @param old_owner The current owner.
 * @param new_owner The new owner.
 */
static void TransferVehicles(GroupID group, CompanyID old_owner, CompanyID new_owner)
{
	Group *top_group = Group::Get(group);
	const VehicleType vt = top_group->vehicle_type;
	Company *seller = Company::Get(old_owner);
	Company *buyer = Company::Get(new_owner);

	std::vector<Vehicle *> vehicles;
	std::set<VehicleID> vehicle_ids;
	IterateVehiclesInGroup(old_owner, top_group, [&](Vehicle *v) {
		vehicles.push_back(v);
		vehicle_ids.insert(v->index);
	});

	std::vector<Group *> groups;
	for (Group *g : Group::Iterate()) {
		if (g->owner == old_owner && GroupIsInGroup(g->index, group)) groups.push_back(g);
	}

	/* This depends on the owner of the vehicles, it is initialised again below. */
	ClearOrderDestinationRefcountMap();

	/* Orders can't be shared between companies. Vehicles which are sold together continue to share orders with each other. */
	std::map<OrderListID, Vehicle *> split_orders;
	for (Vehicle *v : vehicles) {
		if (!v->IsOrderListShared()) continue;
		bool split = false;
		for (const Vehicle *u = v->FirstShared(); u != nullptr; u = u->NextShared()) {
			if (!vehicle_ids.contains(u->index)) {
				split = true;
				break;
			}
		}
		if (!split) continue;
		auto [iter, inserted] = split_orders.try_emplace(v->orders->index, v);
		SplitSharedOrders(v, inserted ? nullptr : iter->second);
	}

	/* Remove everything which belongs to the seller. */
	for (Vehicle *v : vehicles) {
		if (v->vehicle_flags.Test(VehicleFlag::HaveSlot)) {
			TraceRestrictRemoveVehicleFromAllSlots(v->index);
			v->vehicle_flags.Reset(VehicleFlag::HaveSlot);
		}
		OrderBackup::ClearVehicle(v);

		for (WindowClass cls : {WindowClass::VehicleView, WindowClass::VehicleOrders, WindowClass::VehicleRefit, WindowClass::VehicleDetails,
				WindowClass::VehicleTimetable, WindowClass::ScheduledDispatchSlots, WindowClass::VehicleCargoTypeLoadOrders,
				WindowClass::VehicleCargoTypeUnloadOrders, WindowClass::VehicleOrderImportErrors}) {
			CloseWindowById(cls, v->index);
		}
		if (v->orders != nullptr) {
			CloseWindowById(GetWindowClassForVehicleType(vt), VehicleListIdentifier(VehicleListType::VehicleSharedOrders, vt, old_owner, v->FirstShared()->index).ToWindowNumber());
		}

		GroupStatistics::CountVehicle(v, -1);
		for (Vehicle *u = v; u != nullptr; u = u->Next()) {
			if (u->IsEngineCountable()) GroupStatistics::CountEngine(u, -1);
		}
		seller->freeunits[vt].ReleaseID(v->unitnumber);
	}

	for (Group *g : groups) {
		OrderBackup::ClearGroup(g->index);
		for (const EngineRenew *er : EngineRenew::Iterate()) {
			if (er->group_id == g->index) RemoveEngineReplacementForCompany(seller, er->from, g->index, DoCommandFlag::Execute);
		}
		RemoveTemplateReplacementsFromGroupToBeDeleted(g);
		seller->freegroups.ReleaseID(g->number);
		g->owner = new_owner;
		g->number = buyer->freegroups.UseID(buyer->freegroups.NextID());
	}
	top_group->parent = GroupID::Invalid();
	if (vt == VehicleType::Train) ReindexTemplateReplacements();

	for (Vehicle *v : vehicles) {
		if (!v->ServiceIntervalIsCustom()) {
			v->SetServiceInterval(CompanyServiceInterval(buyer, vt));
			v->SetServiceIntervalIsPercent(buyer->settings.vehicle.servint_ispercent);
		}
		for (Vehicle *u = v; u != nullptr; u = u->Next()) {
			u->owner = new_owner;
			u->colourmap = PAL_NONE;
			u->InvalidateNewGRFCache();
			u->InvalidateImageCache();
			if (u->IsEngineCountable()) GroupStatistics::CountEngine(u, 1);
		}
		GroupStatistics::CountVehicle(v, 1);
		v->unitnumber = buyer->freeunits[vt].UseID(buyer->freeunits[vt].NextID());

		/* The buyer can't use the slots and counters of the seller. */
		TraceRestrictRemoveNonOwnedReferencesFromOrder(&v->current_order, new_owner);
		if (v->FirstShared() == v) {
			for (Order *order : v->Orders()) TraceRestrictRemoveNonOwnedReferencesFromOrder(order, new_owner);
		}
	}

	UpdateCompanyGroupLiveries(buyer);
	GroupStatistics::UpdateAutoreplace(old_owner);
	GroupStatistics::UpdateAutoreplace(new_owner);
	IntialiseOrderDestinationRefcountMap();

	CloseWindowById(WindowClass::ReplaceVehicle, vt);
	InvalidateWindowClassesData(GetWindowClassForVehicleType(vt));
	InvalidateWindowClassesData(WindowClass::VehicleDepot);
	InvalidateWindowClassesData(WindowClass::DepartureBoard);
	InvalidateWindowClassesData(WindowClass::TraceRestrictSlots);
	InvalidateWindowClassesData(WindowClass::TemplateReplacementGuiMain);
	InvalidateWindowData(WindowClass::CompanyLivery, old_owner, to_underlying(vt));
	InvalidateWindowData(WindowClass::CompanyLivery, new_owner, to_underlying(vt));
	SetWindowDirty(WindowClass::Company, old_owner);
	SetWindowDirty(WindowClass::Company, new_owner);
	MarkWholeScreenDirty();
}

/**
 * Is the setting enabled which allows this auction?
 * @param offer The auction.
 * @return True if the setting is enabled.
 */
static bool IsAuctionEnabled(const InfrastructureSaleOffer &offer)
{
	return _networking && (offer.IsVehicleSale() ? _settings_game.economy.vehicle_sale : _settings_game.economy.infrastructure_sale);
}

/**
 * Is what is on offer still the same as when the auction was started?
 * @param seller The company which started the auction.
 * @param offer The auction.
 * @return True if nothing has changed.
 */
static bool IsAuctionUnchanged(CompanyID seller, const InfrastructureSaleOffer &offer)
{
	if (offer.IsVehicleSale()) {
		const VehicleSaleSurvey survey = SurveyVehiclesForSale(seller, offer.group);
		return survey.count > 0 && survey.layout == offer.layout;
	}
	return SurveyInfrastructureForSale(seller, offer.GetArea(), offer.types).layout == offer.layout;
}

/**
 * Is the infrastructure sharing enabled which an auction needs?
 * @param seller The company which started the auction.
 * @param offer The auction.
 * @return True if the sale is allowed.
 */
static bool IsAuctionAllowed(CompanyID seller, const InfrastructureSaleOffer &offer)
{
	if (offer.IsVehicleSale()) {
		const Group *g = Group::GetIfValid(offer.group);
		return g == nullptr || IsInfrastructureSharingEnabled(g->vehicle_type);
	}

	if (!IsInfrastructureSaleAllowed(offer.types)) return false;
	if (offer.types.Test(InfrastructureSaleType::Waypoint) && offer.timeout % TICKS_PER_SECOND == 0 &&
			IsInfrastructureSharingEnabled(VehicleType::Train) != IsInfrastructureSharingEnabled(VehicleType::Road)) {
		/* Waypoints may be for either trains or road vehicles, check whether those on offer can still be sold. */
		return SurveyInfrastructureForSale(seller, offer.GetArea(), offer.types).types.Test(InfrastructureSaleType::Waypoint);
	}
	return true;
}

/**
 * Get the message for when what is on offer has changed.
 * @param offer The auction.
 * @return The message.
 */
static StringID GetAuctionChangedMessage(const InfrastructureSaleOffer &offer)
{
	return offer.IsVehicleSale() ? STR_SELL_VEHICLES_CHANGED : STR_SELL_INFRASTRUCTURE_CHANGED;
}

/**
 * Can a company bid for the infrastructure of another company?
 * @param c The company.
 * @param seller The company selling the infrastructure.
 * @return True if the company can bid.
 */
static bool CanCompanyBidForInfrastructure(const Company *c, CompanyID seller)
{
	/* AIs have no means of bidding. Exclude companies going bankrupt themselves. */
	return c->index != seller && !c->is_ai && (c->bankrupt_asked.None() || (c->bankrupt_flags & CBRF_SALE_ONLY));
}

/**
 * End an auction without selling the infrastructure, and tell the seller and the highest bidder why.
 * @param seller The company which started the auction.
 * @param message The message to show.
 * @param detail Further details of the message, if any.
 */
static void CancelInfrastructureSale(CompanyID seller, StringID message, StringID detail = INVALID_STRING_ID)
{
	InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);
	const bool show = IsInteractiveCompany(seller) || (offer.HasBid() && IsInteractiveCompany(offer.bidder));

	ReturnInfrastructureSaleBid(offer);
	RemoveInfrastructureSaleOffer(seller);
	if (show) ShowErrorMessage(GetEncodedString(message), detail == INVALID_STRING_ID ? EncodedString{} : GetEncodedString(detail), WarningLevel::Info);
}

/**
 * Create the data for news about an auction.
 * @param title The title of the news.
 * @param c The company which started the auction.
 * @param layout Checksum of what is on offer.
 * @param vehicle_sale Whether this is an auction of vehicles, instead of infrastructure.
 */
AuctionNewsInformation::AuctionNewsInformation(StringID title, const Company *c, uint64_t layout, bool vehicle_sale) :
	CompanyNewsInformation(title, c), seller(c->index), layout(layout), vehicle_sale(vehicle_sale)
{
}

/** Is the auction of this news still running? */
bool AuctionNewsInformation::IsAuctionActive() const
{
	const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(this->seller);
	return offer.IsActive() && offer.IsVehicleSale() == this->vehicle_sale && offer.layout == this->layout;
}

/**
 * Tell everyone about a new auction, the news can be used to return to the auction.
 * @param seller The company which started the auction.
 * @param offer What is on offer.
 */
static void AddAuctionNews(CompanyID seller, const InfrastructureSaleOffer &offer)
{
	auto ani = std::make_unique<AuctionNewsInformation>(STR_NEWS_AUCTION_TITLE, Company::Get(seller), offer.layout, offer.IsVehicleSale());

	EncodedString headline;
	if (offer.IsVehicleSale()) {
		StringID str;
		switch (Group::Get(offer.group)->vehicle_type) {
			case VehicleType::Train: str = STR_NEWS_AUCTION_VEHICLES_TRAIN; break;
			case VehicleType::Road: str = STR_NEWS_AUCTION_VEHICLES_ROAD_VEHICLE; break;
			case VehicleType::Ship: str = STR_NEWS_AUCTION_VEHICLES_SHIP; break;
			case VehicleType::Aircraft: str = STR_NEWS_AUCTION_VEHICLES_AIRCRAFT; break;
			default: NOT_REACHED();
		}
		headline = GetEncodedString(str, ani->company_name, GetString(STR_GROUP_NAME, offer.group));
	} else {
		headline = GetEncodedString(STR_NEWS_AUCTION_INFRASTRUCTURE, ani->company_name);
	}
	AddCompanyNewsItem(std::move(headline), std::move(ani));
}

/**
 * Tell everyone about a completed auction.
 * @param seller The company which sold something.
 * @param sale What was sold, and the winning bid.
 */
static void AddAuctionSoldNews(CompanyID seller, const InfrastructureSaleOffer &sale)
{
	auto cni = std::make_unique<CompanyNewsInformation>(STR_NEWS_AUCTION_TITLE, Company::Get(seller), Company::Get(sale.bidder));

	EncodedString headline = sale.IsVehicleSale()
		? GetEncodedString(STR_NEWS_AUCTION_VEHICLES_SOLD, cni->other_company_name, cni->company_name, sale.bid, GetString(STR_GROUP_NAME, sale.group))
		: GetEncodedString(STR_NEWS_AUCTION_INFRASTRUCTURE_SOLD, cni->other_company_name, cni->company_name, sale.bid);
	AddCompanyNewsItem(std::move(headline), std::move(cni));
}

/**
 * Sell what is on offer in the auction of a company to the highest bidder, and end the auction.
 * @param seller The company which started the auction.
 * @pre There is a bid, what is on offer has not changed since the auction started, and the bidder can receive it.
 */
static void CompleteInfrastructureSale(CompanyID seller)
{
	const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);
	assert(offer.HasBid());

	const InfrastructureSaleOffer sale = offer;
	RemoveInfrastructureSaleOffer(seller);
	AddAuctionSoldNews(seller, sale);

	/* The buyer already paid when bidding. */
	SubtractMoneyFromCompany(seller, CommandCost(ExpensesType::Other, -sale.bid));
	if (sale.IsVehicleSale()) {
		TransferVehicles(sale.group, seller, sale.bidder);
	} else {
		TransferInfrastructure(InfrastructureSaleArea(seller, sale.GetArea(), sale.types).GetItems(), seller, sale.bidder);
	}

	if (IsInteractiveCompany(seller)) {
		ShowErrorMessage(GetEncodedString(sale.IsVehicleSale() ? STR_SELL_VEHICLES_SOLD : STR_SELL_INFRASTRUCTURE_SOLD, sale.bidder, sale.bid), {}, WarningLevel::Info);
	}
	if (IsInteractiveCompany(sale.bidder)) {
		ShowErrorMessage(GetEncodedString(sale.IsVehicleSale() ? STR_BUY_VEHICLES_WON : STR_BUY_INFRASTRUCTURE_WON, seller, sale.bid), {}, WarningLevel::Info);
	}
}

/**
 * Handle the auction of a company.
 * @param seller The company which started the auction.
 */
static void HandleInfrastructureSaleOffer(CompanyID seller)
{
	InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);

	if (offer.IsVehicleSale() && !Group::IsValidID(offer.group)) {
		CancelInfrastructureSale(seller, GetAuctionChangedMessage(offer));
		return;
	}
	if (!IsAuctionAllowed(seller, offer)) {
		CancelInfrastructureSale(seller, STR_SELL_INFRASTRUCTURE_SHARING_DISABLED);
		return;
	}

	if (offer.timeout > 0) {
		offer.timeout--;
		if (offer.timeout > 0) return;
	}

	if (!offer.HasBid()) {
		CancelInfrastructureSale(seller, offer.IsVehicleSale() ? STR_SELL_VEHICLES_NO_BUYER : STR_SELL_INFRASTRUCTURE_NO_BUYER);
		return;
	}
	if (!offer.IsReserveMet()) {
		/* The seller could have accepted the bid, but did not. */
		CancelInfrastructureSale(seller, STR_SELL_INFRASTRUCTURE_RESERVE_NOT_MET);
		return;
	}
	if (!IsAuctionUnchanged(seller, offer)) {
		CancelInfrastructureSale(seller, GetAuctionChangedMessage(offer));
		return;
	}
	if (offer.IsVehicleSale()) {
		const CommandCost ret = CheckCompanyCanReceiveVehicles(offer.bidder, seller, offer.group);
		if (ret.Failed()) {
			CancelInfrastructureSale(seller, STR_ERROR_CAN_T_SELL_VEHICLES, ret.GetErrorMessage());
			return;
		}
	}

	CompleteInfrastructureSale(seller);
}

/** Called every tick to update the auctions. */
void OnTick_InfrastructureSales()
{
	for (const Company *c : Company::Iterate()) {
		InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(c->index);
		if (!offer.IsActive()) continue;
		/* Auctions are only available in multiplayer, end any from a multiplayer savegame or from before the setting was disabled. */
		if (IsAuctionEnabled(offer)) {
			HandleInfrastructureSaleOffer(c->index);
		} else {
			ReturnInfrastructureSaleBid(offer);
			RemoveInfrastructureSaleOffer(c->index);
		}
	}
}

/**
 * Check whether the current company can start an auction, and start it.
 * @param flags type of operation
 * @param new_offer what to offer
 * @param minutes the duration in minutes of real time
 * @return the cost of this operation or an error
 */
static CommandCost StartAuction(DoCommandFlags flags, const InfrastructureSaleOffer &new_offer, uint8_t minutes)
{
	InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(_current_company);
	if (offer.IsActive()) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_ALREADY_OFFERED);

	bool has_candidate = false;
	for (const Company *c : Company::Iterate()) {
		if (CanCompanyBidForInfrastructure(c, _current_company)) has_candidate = true;
	}
	if (!has_candidate) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NO_COMPANIES);

	if (flags.Test(DoCommandFlag::Execute)) {
		offer = new_offer;
		offer.timeout = minutes * AUCTION_TICKS_PER_MINUTE;

		AddAuctionNews(_current_company, offer);

		/* Show the auction to all companies at the same time, including the seller. */
		if (IsInteractiveCompany(_local_company)) ShowBuyInfrastructureDialog(_current_company);
		SetAuctionButtonsDirty(_current_company);
	}
	return CommandCost();
}

/**
 * Is this a valid duration of an auction?
 * @param minutes The duration in minutes of real time.
 * @return True if the duration is valid.
 */
static bool IsValidAuctionDuration(uint8_t minutes)
{
	return IsInsideMM(minutes, MIN_AUCTION_MINUTES, MAX_AUCTION_MINUTES + 1);
}

/**
 * Start an auction of infrastructure of the current company within an area.
 * @param flags type of operation
 * @param tile one corner of the area
 * @param end_tile the opposite corner of the area
 * @param diagonal whether the area is a diagonal rectangle
 * @param types the types of infrastructure to sell
 * @param reserve the lowest bid which wins without the seller having to accept it
 * @param minutes the duration in minutes of real time
 * @return the cost of this operation or an error
 */
CommandCost CmdOfferInfrastructureForSale(DoCommandFlags flags, TileIndex tile, TileIndex end_tile, bool diagonal, InfrastructureSaleTypes types, Money reserve, uint8_t minutes)
{
	if (!_networking) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_MULTIPLAYER_ONLY);
	if (!Company::IsValidHumanID(_current_company)) return CMD_ERROR;
	if (!_settings_game.economy.infrastructure_sale) return CMD_ERROR;
	if (tile >= Map::Size() || end_tile >= Map::Size() || !types.IsValid() || reserve < 0 || !IsValidAuctionDuration(minutes)) return CMD_ERROR;

	/* The seller's vehicles must be able to continue using what is sold. */
	if (!IsInfrastructureSaleAllowed(types)) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NEEDS_SHARING);

	const InfrastructureSaleSurvey survey = SurveyInfrastructureForSale(_current_company, {tile, end_tile, diagonal}, types);
	if (survey.IsEmpty()) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NOTHING);

	InfrastructureSaleOffer offer;
	offer.start_tile = tile;
	offer.end_tile = end_tile;
	offer.diagonal = diagonal;
	offer.types = survey.types; // Only what is actually there, so that unrelated setting changes don't matter.
	offer.layout = survey.layout;
	offer.reserve = reserve;
	return StartAuction(flags, offer, minutes);
}

/**
 * Start an auction of a group of vehicles of the current company, including its subgroups.
 * @param flags type of operation
 * @param group the group to sell
 * @param reserve the lowest bid which wins without the seller having to accept it
 * @param minutes the duration in minutes of real time
 * @return the cost of this operation or an error
 */
CommandCost CmdOfferVehiclesForSale(DoCommandFlags flags, GroupID group, Money reserve, uint8_t minutes)
{
	if (!_networking) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_MULTIPLAYER_ONLY);
	if (!Company::IsValidHumanID(_current_company)) return CMD_ERROR;
	if (!_settings_game.economy.vehicle_sale) return CMD_ERROR;
	if (reserve < 0 || !IsValidAuctionDuration(minutes)) return CMD_ERROR;

	const Group *g = Group::GetIfValid(group);
	if (g == nullptr || g->owner != _current_company) return CMD_ERROR;

	/* The vehicles must be able to continue using the infrastructure of the seller. */
	if (!IsInfrastructureSharingEnabled(g->vehicle_type)) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NEEDS_SHARING);

	const VehicleSaleSurvey survey = SurveyVehiclesForSale(_current_company, group);
	if (survey.count == 0) return CommandCost(STR_ERROR_SELL_VEHICLES_NOTHING);

	InfrastructureSaleOffer offer;
	offer.group = group;
	offer.layout = survey.layout;
	offer.reserve = reserve;
	return StartAuction(flags, offer, minutes);
}

/**
 * Bid for the infrastructure or vehicles which another company is auctioning, this may be below the reserve price.
 * The bid is paid immediately, and is returned if another company bids more or if the sale can't be completed.
 * @param flags type of operation
 * @param seller the company which started the auction
 * @param bid the amount to bid
 * @param layout the layout checksum of the auction, this guards against it having been replaced by another
 * @return the cost of this operation or an error
 */
CommandCost CmdBidForInfrastructure(DoCommandFlags flags, CompanyID seller, Money bid, uint64_t layout)
{
	if (!Company::IsValidID(seller)) return CMD_ERROR;

	const Company *c = Company::GetIfValid(_current_company);
	if (c == nullptr || !CanCompanyBidForInfrastructure(c, seller)) return CMD_ERROR;

	InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);
	if (!offer.IsActive() || offer.layout != layout) return CommandCost(STR_ERROR_BUY_INFRASTRUCTURE_NO_LONGER_OFFERED);
	if (!IsAuctionEnabled(offer)) return CMD_ERROR;
	if (!IsAuctionAllowed(seller, offer)) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NEEDS_SHARING);
	if (bid < offer.GetMinimumBid()) return CommandCostWithParam(STR_ERROR_BUY_INFRASTRUCTURE_BID_TOO_LOW, offer.GetMinimumBid());
	if (!IsAuctionUnchanged(seller, offer)) return CommandCost(GetAuctionChangedMessage(offer));
	if (offer.IsVehicleSale()) {
		CommandCost ret = CheckCompanyCanReceiveVehicles(_current_company, seller, offer.group);
		if (ret.Failed()) return ret;
	}

	/* When a company raises its own bid, it only has to pay the difference. */
	const bool raise = offer.bidder == _current_company;
	const Money cost = raise ? bid - offer.bid : bid;

	/* Only funds in excess of the loan can be used, unless enabled. This prevents transferring loaned money to other companies. */
	if (!_settings_game.economy.infrastructure_sale_loaned_money && !_settings_game.difficulty.infinite_money &&
			c->money - c->current_loan < cost) {
		return CommandCost(STR_ERROR_BUY_INFRASTRUCTURE_LOANED_MONEY);
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		if (!raise) {
			const CompanyID outbid = offer.bidder;
			ReturnInfrastructureSaleBid(offer);
			/* Show the auction again to the company which was outbid, in case they closed the window. */
			if (outbid != CompanyID::Invalid() && IsInteractiveCompany(outbid)) ShowBuyInfrastructureDialog(seller);
		}
		offer.bidder = _current_company;
		offer.bid = bid;
		offer.timeout = std::max(offer.timeout, INFRASTRUCTURE_SALE_BID_TIMEOUT);
		InvalidateWindowData(WindowClass::BuyInfrastructure, seller);
	}
	return CommandCost(ExpensesType::Other, cost);
}

/**
 * Cancel the auction of the current company, this is only possible while there are no bids.
 * @param flags type of operation
 * @param layout the layout checksum of the auction, this guards against it having been replaced by another
 * @return the cost of this operation or an error
 */
CommandCost CmdCancelInfrastructureSale(DoCommandFlags flags, uint64_t layout)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;

	const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(_current_company);
	if (!offer.IsActive() || offer.layout != layout) return CommandCost(STR_ERROR_BUY_INFRASTRUCTURE_NO_LONGER_OFFERED);
	if (offer.HasBid()) return CommandCost(STR_ERROR_CANCEL_INFRASTRUCTURE_SALE_HAS_BID);

	if (flags.Test(DoCommandFlag::Execute)) RemoveInfrastructureSaleOffer(_current_company);
	return CommandCost();
}

/**
 * Accept the highest bid in the auction of the current company, this may be below the reserve price.
 * @param flags type of operation
 * @param bid the bid to accept, any higher bid which was made in the meantime is accepted instead
 * @param layout the layout checksum of the auction, this guards against it having been replaced by another
 * @return the cost of this operation or an error
 */
CommandCost CmdAcceptInfrastructureBid(DoCommandFlags flags, Money bid, uint64_t layout)
{
	if (!Company::IsValidID(_current_company)) return CMD_ERROR;

	const CompanyID seller = _current_company;
	const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);
	if (!offer.IsActive() || offer.layout != layout) return CommandCost(STR_ERROR_BUY_INFRASTRUCTURE_NO_LONGER_OFFERED);
	if (!offer.HasBid() || offer.bid < bid) return CommandCost(STR_ERROR_ACCEPT_INFRASTRUCTURE_BID_GONE);
	if (!IsAuctionEnabled(offer)) return CMD_ERROR;
	if (!IsAuctionAllowed(seller, offer)) return CommandCost(STR_ERROR_SELL_INFRASTRUCTURE_NEEDS_SHARING);
	if (!IsAuctionUnchanged(seller, offer)) return CommandCost(GetAuctionChangedMessage(offer));
	if (offer.IsVehicleSale()) {
		CommandCost ret = CheckCompanyCanReceiveVehicles(offer.bidder, seller, offer.group);
		if (ret.Failed()) return ret;
	}

	if (flags.Test(DoCommandFlag::Execute)) CompleteInfrastructureSale(seller);
	return CommandCost();
}
