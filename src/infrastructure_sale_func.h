/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_func.h Functions related to companies offering infrastructure for sale to other companies. */

#ifndef INFRASTRUCTURE_SALE_FUNC_H
#define INFRASTRUCTURE_SALE_FUNC_H

#include "infrastructure_sale_type.h"

InfrastructureSaleOffer &GetInfrastructureSaleOffer(CompanyID seller);
InfrastructureSaleSurvey SurveyInfrastructureForSale(Owner owner, const InfrastructureSaleTileArea &ta, InfrastructureSaleTypes types);

InfrastructureSaleVehicleTypes GetInfrastructureSaleVehicleTypes(InfrastructureSaleType type);
bool IsInfrastructureSaleAllowed(InfrastructureSaleTypes types);

VehicleSaleSurvey SurveyVehiclesForSale(CompanyID owner, GroupID group);
std::vector<VehicleID> GetVehiclesForSale(CompanyID owner, GroupID group);

void ClearInfrastructureSaleOffers();
void RemoveCompanyFromInfrastructureSales(CompanyID company);
void OnTick_InfrastructureSales();

bool CanLocalCompanySellInfrastructure();
void ShowSellInfrastructureToolbar();
bool CanLocalCompanySellVehicles();
void ShowBuyInfrastructureDialog(CompanyID seller);
void ShowActiveAuctions();

#endif /* INFRASTRUCTURE_SALE_FUNC_H */
