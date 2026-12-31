/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_type.h Types related to companies offering infrastructure for sale to other companies. */

#ifndef INFRASTRUCTURE_SALE_TYPE_H
#define INFRASTRUCTURE_SALE_TYPE_H

#include "company_type.h"
#include "economy_type.h"
#include "group_type.h"
#include "tilearea_type.h"
#include "vehicle_type.h"
#include "core/enum_type.hpp"

/**
 * Types of infrastructure which can be sold.
 * This is the same order as the buttons in #SellInfrastructureToolbarWidgets.
 */
enum class InfrastructureSaleType : uint8_t {
	Track,        ///< Rail track, including signals, level crossings, rail bridges and rail tunnels.
	RailDepot,    ///< Train depots.
	RailStation,  ///< Rail stations.
	Waypoint,     ///< Rail and road waypoints.
	Road,         ///< Road and tram track, including road bridges and road tunnels.
	RoadDepot,    ///< Road vehicle depots.
	BusStation,   ///< Bus stops.
	LorryStation, ///< Lorry stops.
	Canal,        ///< Canals, locks and aqueducts.
	ShipDepot,    ///< Ship depots.
	Dock,         ///< Docks.
	Airport,      ///< Airports.
	End,          ///< End marker.
};

/** Bitset of \c InfrastructureSaleType elements. */
using InfrastructureSaleTypes = EnumBitSet<InfrastructureSaleType, uint16_t, InfrastructureSaleType::End>;

/** Bitset of the types of vehicle which use a type of infrastructure. */
using InfrastructureSaleVehicleTypes = EnumBitSet<VehicleType, uint8_t>;

/** Summary of the infrastructure of a company, within an area, which can be sold. */
struct InfrastructureSaleSurvey {
	std::array<uint32_t, to_underlying(InfrastructureSaleType::End)> counts{}; ///< Number of tiles of each type of infrastructure.
	InfrastructureSaleTypes types{}; ///< Types of infrastructure which are present.
	Money value = 0;     ///< Value of the infrastructure, approximately the cost of building it.
	uint64_t layout = 0; ///< Checksum of the infrastructure, used to detect changes after the offer was made.

	/** Is there nothing to sell? */
	bool IsEmpty() const
	{
		return std::ranges::all_of(this->counts, [](uint32_t count) { return count == 0; });
	}
};

/** Shortest duration of an auction which can be chosen, in minutes of real time. */
static constexpr uint8_t MIN_AUCTION_MINUTES = 1;
/** Longest duration of an auction which can be chosen, in minutes of real time. */
static constexpr uint8_t MAX_AUCTION_MINUTES = 10;
/** Default duration of an auction, in minutes of real time. */
static constexpr uint8_t DEFAULT_AUCTION_MINUTES = 2;

/** Summary of the vehicles in a group, including its subgroups. */
struct VehicleSaleSurvey {
	uint32_t count = 0;  ///< Number of vehicles, a train is a single vehicle.
	Money value = 0;     ///< Current value of the vehicles.
	uint64_t layout = 0; ///< Checksum of the vehicles, used to detect changes after the offer was made.
};

/** An area which was selected for sale, either a normal or a diagonal rectangle. */
struct InfrastructureSaleTileArea {
	TileIndex start_tile;  ///< One corner of the area.
	TileIndex end_tile;    ///< The opposite corner of the area.
	bool diagonal = false; ///< Whether the area is a diagonal rectangle.

	bool Contains(TileIndex tile) const
	{
		if (this->diagonal) return DiagonalTileArea(this->start_tile, this->end_tile).Contains(tile);
		return OrthogonalTileArea(this->start_tile, this->end_tile).Contains(tile);
	}

	OrthogonalOrDiagonalTileIterator Iterate() const { return OrthogonalOrDiagonalTileIterator(this->start_tile, this->end_tile, this->diagonal); }
};

/** Auction by a company of either infrastructure which it owns in an area, or of a group of vehicles. */
struct InfrastructureSaleOffer {
	TileIndex start_tile = INVALID_TILE;     ///< One corner of the area, or INVALID_TILE if this is not an auction of infrastructure.
	TileIndex end_tile = INVALID_TILE;       ///< The opposite corner of the area.
	bool diagonal = false;                   ///< Whether the area is a diagonal rectangle.
	InfrastructureSaleTypes types{};         ///< Types of infrastructure on offer.
	GroupID group = GroupID::Invalid();      ///< Group of vehicles on offer, or GroupID::Invalid() if this is not an auction of vehicles.
	uint64_t layout = 0;                     ///< Checksum of what is on offer when the auction was started.
	Money reserve = 0;                       ///< Lowest bid which wins without the seller having to accept it.
	Money bid = 0;                           ///< Highest bid so far, this has already been taken from the bidder.
	CompanyID bidder = CompanyID::Invalid(); ///< The company which made the highest bid, if any.
	uint16_t timeout = 0;                    ///< Ticks remaining until the auction ends.

	bool HasBid() const { return this->bidder != CompanyID::Invalid(); }

	/** Get the lowest bid which is currently acceptable, bids have to increase by at least 5%. */
	Money GetMinimumBid() const
	{
		if (!this->HasBid()) return 1;
		return this->bid + std::max(this->bid / 20, Money{1});
	}

	/** Is there a bid, which is at least the reserve price? */
	bool IsReserveMet() const { return this->HasBid() && this->bid >= this->reserve; }

	bool IsVehicleSale() const { return this->group != GroupID::Invalid(); }
	bool IsActive() const { return this->start_tile != INVALID_TILE || this->IsVehicleSale(); }
	InfrastructureSaleTileArea GetArea() const { return {this->start_tile, this->end_tile, this->diagonal}; }
};

#endif /* INFRASTRUCTURE_SALE_TYPE_H */
