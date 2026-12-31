/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_cmd.h Command definitions related to companies offering infrastructure for sale to other companies. */

#ifndef INFRASTRUCTURE_SALE_CMD_H
#define INFRASTRUCTURE_SALE_CMD_H

#include "command_type.h"
#include "company_type.h"
#include "infrastructure_sale_type.h"
#include "tile_type.h"

DEF_CMD_TUPLE   (Commands::OfferInfrastructureForSale, CmdOfferInfrastructureForSale,         {}, CommandType::MoneyManagement, CmdDataT<TileIndex, bool, InfrastructureSaleTypes, Money, uint8_t>)
DEF_CMD_TUPLE_NT(Commands::OfferVehiclesForSale,       CmdOfferVehiclesForSale,               {}, CommandType::MoneyManagement, CmdDataT<GroupID, Money, uint8_t>)
DEF_CMD_TUPLE_NT(Commands::BidForInfrastructure,       CmdBidForInfrastructure,               {}, CommandType::MoneyManagement, CmdDataT<CompanyID, Money, uint64_t>)
DEF_CMD_TUPLE_NT(Commands::CancelInfrastructureSale,   CmdCancelInfrastructureSale,           {}, CommandType::MoneyManagement, CmdDataT<uint64_t>)
DEF_CMD_TUPLE_NT(Commands::AcceptInfrastructureBid,    CmdAcceptInfrastructureBid,            {}, CommandType::MoneyManagement, CmdDataT<Money, uint64_t>)

#endif /* INFRASTRUCTURE_SALE_CMD_H */
