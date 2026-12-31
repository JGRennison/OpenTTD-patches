/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_sl.cpp Code handling saving and loading of offers of infrastructure for sale. */

#include "../stdafx.h"
#include "../infrastructure_sale_func.h"
#include "../map_func.h"

#include "saveload.h"

#include "../safeguards.h"

static const NamedSaveLoad _infrastructure_sale_desc[] = {
	NSL("start_tile", SLE_VAR(InfrastructureSaleOffer, start_tile, SLE_UINT32)),
	NSL("end_tile",   SLE_VAR(InfrastructureSaleOffer, end_tile,   SLE_UINT32)),
	NSL("diagonal",   SLE_VAR(InfrastructureSaleOffer, diagonal,   SLE_BOOL)),
	NSL("types",      SLE_VAR(InfrastructureSaleOffer, types,      SLE_UINT16)),
	NSL("group",      SLE_VAR(InfrastructureSaleOffer, group,      SLE_UINT16)),
	NSL("layout",     SLE_VAR(InfrastructureSaleOffer, layout,     SLE_UINT64)),
	NSL("reserve",    SLE_VAR(InfrastructureSaleOffer, reserve,    SLE_INT64)),
	NSL("bid",        SLE_VAR(InfrastructureSaleOffer, bid,        SLE_INT64)),
	NSL("bidder",     SLE_VAR(InfrastructureSaleOffer, bidder,     SLE_UINT8)),
	NSL("timeout",    SLE_VAR(InfrastructureSaleOffer, timeout,    SLE_UINT16)),
};

static void Save_INFS()
{
	SaveLoadTableData slt = SlTableHeader(_infrastructure_sale_desc);

	for (CompanyID c = CompanyID::Begin(); c < MAX_COMPANIES; ++c) {
		InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(c);
		if (!offer.IsActive()) continue;
		SlSetArrayIndex(c);
		SlObjectSaveFiltered(&offer, slt);
	}
}

static void Load_INFS()
{
	SaveLoadTableData slt = SlTableHeader(_infrastructure_sale_desc);

	int index;
	while ((index = SlIterateArray()) != -1) {
		InfrastructureSaleOffer offer;
		SlObjectLoadFiltered(&offer, slt);
		if (index >= MAX_COMPANIES || (!offer.IsVehicleSale() && (offer.start_tile >= Map::Size() || offer.end_tile >= Map::Size()))) SlErrorCorrupt("Invalid infrastructure sale offer");
		GetInfrastructureSaleOffer(CompanyID(index)) = offer;
	}
}

extern const ChunkHandler infrastructure_sale_chunk_handlers[] = {
	{ 'INFS', Save_INFS, Load_INFS, nullptr, nullptr, ChunkType::Table },
};

extern const ChunkHandlerTable _infrastructure_sale_chunk_handlers(infrastructure_sale_chunk_handlers);
