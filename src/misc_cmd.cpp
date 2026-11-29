/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file misc_cmd.cpp Some misc functions that are better fitted in other files, but never got moved there... */

#include "stdafx.h"
#include "openttd.h"
#include "command_func.h"
#include "economy_func.h"
#include "window_func.h"
#include "textbuf_gui.h"
#include "network/network.h"
#include "network/network_func.h"
#include "strings_func.h"
#include "company_func.h"
#include "company_gui.h"
#include "company_base.h"
#include "tile_map.h"
#include "texteff.hpp"
#include "core/backup_type.hpp"
#include "cheat_type.h"
#include "settings_cmd.h"
#include "misc_cmd.h"
#include "video/video_driver_base.hpp"

#include "table/strings.h"

#include "safeguards.h"

/**
 * Increase the loan of your company.
 * @param flags operation to perform
 * @param cmd when LoanCommand::Interval: loans LOAN_INTERVAL,
 *            when LoanCommand::Max: loans the maximum loan permitting money (press CTRL),
 *            when LoanCommand::Amount: loans the amount specified in \c amount
 * @param amount amount to increase the loan with, multitude of LOAN_INTERVAL. Only used when cmd == LoanCommand::Amount.
 * @return the cost of this operation or an error
 */
CommandCost CmdIncreaseLoan(DoCommandFlags flags, LoanCommand cmd, Money amount)
{
	Company *c = Company::Get(_current_company);
	Money max_loan = c->GetMaxLoan();
	if (c->current_loan >= max_loan) {
		return CommandCostWithParam(STR_ERROR_MAXIMUM_PERMITTED_LOAN, max_loan);
	}

	Money loan;
	switch (cmd) {
		default: return CMD_ERROR; // Invalid method
		case LoanCommand::Interval: // Take some extra loan
			loan = LOAN_INTERVAL;
			break;
		case LoanCommand::Max: // Take a loan as big as possible
			loan = max_loan - c->current_loan;
			break;
		case LoanCommand::Amount: // Take the given amount of loan
			loan = amount;
			if (loan < LOAN_INTERVAL || c->current_loan + loan > max_loan || loan % LOAN_INTERVAL != 0) return CMD_ERROR;
			break;
	}

	/* In case adding the loan triggers the overflow protection of Money,
	 * we would essentially be losing money as taking and repaying the loan
	 * immediately would not get us back to the same bank balance anymore. */
	if (c->money > Money::max() - loan) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) {
		c->money        += loan;
		c->current_loan += loan;
		InvalidateCompanyWindows(c, true);
	}

	return CommandCost(ExpensesType::Other);
}

/**
 * Decrease the loan of your company.
 * @param flags operation to perform
 * @param cmd when LoanCommand::Interval: pays back LOAN_INTERVAL,
 *            when LoanCommand::Max: pays back the maximum loan permitting money (press CTRL),
 *            when LoanCommand::Amount: pays back the amount specified in \c amount
 * @param amount amount to decrease the loan with, multitude of LOAN_INTERVAL. Only used when cmd == LoanCommand::Amount.
 * @return the cost of this operation or an error
 */
CommandCost CmdDecreaseLoan(DoCommandFlags flags, LoanCommand cmd, Money amount)
{
	Company *c = Company::Get(_current_company);

	if (c->current_loan == 0) return CommandCost(STR_ERROR_LOAN_ALREADY_REPAID);

	Money loan;
	switch (cmd) {
		default: return CMD_ERROR; // Invalid method
		case LoanCommand::Interval: // Pay back one step
			loan = std::min(c->current_loan, (Money)LOAN_INTERVAL);
			break;
		case LoanCommand::Max: // Pay back as much as possible
			loan = std::max(std::min(c->current_loan, GetAvailableMoneyForCommand()), (Money)LOAN_INTERVAL);
			loan -= loan % LOAN_INTERVAL;
			break;
		case LoanCommand::Amount: // Repay the given amount of loan
			loan = amount;
			if (loan % LOAN_INTERVAL != 0 || loan < LOAN_INTERVAL || loan > c->current_loan) return CMD_ERROR; // Invalid amount to loan
			break;
	}

	if (GetAvailableMoneyForCommand() < loan) {
		return CommandCostWithParam(STR_ERROR_CURRENCY_REQUIRED, loan);
	}

	if (flags.Test(DoCommandFlag::Execute)) {
		c->money        -= loan;
		c->current_loan -= loan;
		InvalidateCompanyWindows(c, true);
	}
	return CommandCost();
}

/**
 * Sets the max loan amount of your company. Does not respect the global loan setting.
 * @param flags Flags whether to test or execute this command.
 * @param company the company ID.
 * @param amount the new max loan amount, will be rounded down to the multitude of LOAN_INTERVAL. If set to COMPANY_MAX_LOAN_DEFAULT reset the max loan to default(global) value.
 * @return zero cost or an error
 */
CommandCost CmdSetCompanyMaxLoan(DoCommandFlags flags, CompanyID company, Money amount)
{
	if (_current_company != OWNER_DEITY) return CMD_ERROR;
	if (amount != COMPANY_MAX_LOAN_DEFAULT) {
		if (amount < 0 || amount > (Money)MAX_LOAN_LIMIT) return CMD_ERROR;
	}

	Company *c = Company::GetIfValid(company);
	if (c == nullptr) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) {
		/* Round the amount down to a multiple of LOAN_INTERVAL. */
		if (amount != COMPANY_MAX_LOAN_DEFAULT) amount -= (int64_t)amount % LOAN_INTERVAL;

		c->max_loan = amount;
		InvalidateCompanyWindows(c, true);
	}
	return CommandCost();
}

/**
 * In case of an unsafe unpause, we want the
 * user to confirm that it might crash.
 * @param confirmed whether the user confirmed their action
 */
static void AskUnsafeUnpauseCallback(Window *, bool confirmed)
{
	if (confirmed) {
		Command<Commands::Pause>::Post(PauseMode::Error, false);
	}
}

/**
 * Pause/Unpause the game (server-only).
 * Set or unset a bit in the pause mode. If pause mode is zero the game is
 * unpaused. A bitset is used instead of a boolean value/counter to have
 * more control over the game when saving/loading, etc.
 * @param flags operation to perform
 * @param mode the pause mode to change
 * @param pause true pauses, false unpauses this mode
 * @return the cost of this operation or an error
 */
CommandCost CmdPause(DoCommandFlags flags, PauseMode mode, bool pause)
{
	switch (mode) {
		case PauseMode::SaveLoad:
		case PauseMode::Error:
		case PauseMode::Normal:
		case PauseMode::GameScript:
		case PauseMode::LinkGraph:
			break;

		case PauseMode::Join:
		case PauseMode::ActiveClients:
			if (!_networking) return CMD_ERROR;
			break;

		default: return CMD_ERROR;
	}
	if (flags.Test(DoCommandFlag::Execute)) {
		if (mode == PauseMode::Normal && _pause_mode.Test(PauseMode::Error)) {
			ShowQuery(
				GetEncodedString(STR_NEWGRF_UNPAUSE_WARNING_TITLE),
				GetEncodedString(STR_NEWGRF_UNPAUSE_WARNING),
				nullptr,
				AskUnsafeUnpauseCallback
			);
		} else {
			PauseModes prev_mode = _pause_mode;

			if (pause) {
				_pause_mode.Set(mode);
			} else {
				_pause_mode.Reset(mode);

				/* If the only remaining reason to be paused is that we saw a command during pause, unpause. */
				if (_pause_mode == PauseMode::CommandDuringPause) {
					_pause_mode = {};
				}
			}

			NetworkHandlePauseChange(prev_mode, mode);

			/* Screensaver should always be inhibited unless we're paused. */
			VideoDriverBase::GetInstance()->SetScreensaverInhibited(_pause_mode.None());
		}

		SetWindowDirty(WindowClass::Statusbar, 0);
		SetWindowDirty(WindowClass::MainToolbar, 0);
	}
	return CommandCost();
}

void UnpauseStepGame(uint32_t steps)
{
	CmdPause(DoCommandFlag::Execute, PauseMode::Normal, false);
	if (_pause_mode.None()) {
		_pause_countdown = steps;
	}
}

/**
 * Change the financial flow of your company.
 * @param amount the amount of money to receive (if positive), or spend (if negative)
 * @return the cost of this operation or an error
 */
CommandCost CmdMoneyCheat(DoCommandFlags flags, Money amount)
{
	if (_networking && !_settings_game.difficulty.money_cheat_in_multiplayer) return CMD_ERROR;
	if (flags.Test(DoCommandFlag::Execute)) {
		_cheats.money.been_used = true;
		SetWindowDirty(WindowClass::Cheat, 0);
	}
	return CommandCost(ExpensesType::Other, -amount);
}

/**
 * Change the financial flow of your company (admin).
 * @param amount the amount of money to receive (if positive), or spend (if negative)
 * @return the cost of this operation or an error
 */
CommandCost CmdMoneyCheatAdmin(DoCommandFlags flags, Money amount)
{
	if (flags.Test(DoCommandFlag::Execute)) {
		_cheats.money.been_used = true;
		SetWindowDirty(WindowClass::Cheat, 0);
	}
	return CommandCost(ExpensesType::Other, -amount);
}

/**
 * Change the value of a cheat setting.
 * @param flags operation to perform
 * @param cheat the cheat number
 * @param value the cheat value
 * @return the cost of this operation or an error
 */
CommandCost CmdCheatSetting(DoCommandFlags flags, CheatNumbers cheat, uint32_t value)
{
	Cheat *cht = nullptr;
	switch (cheat) {
		case CHT_EXTRA_DYNAMITE:
			cht = &_cheats.magic_bulldozer;
			break;

		case CHT_CROSSINGTUNNELS:
			cht = &_cheats.crossing_tunnels;
			break;

		case CHT_NO_JETCRASH:
			cht = &_cheats.no_jetcrash;
			break;

		case CHT_INFLATION_INCOME:
			if (flags.Test(DoCommandFlag::Execute)) {
				_cheats.inflation_income.been_used = true;
				_economy.inflation_payment = Clamp<uint64_t>(value, 1 << 16, MAX_INFLATION);
				if (_economy.inflation_payment > _economy.inflation_prices) {
					_economy.inflation_prices = _economy.inflation_payment;
					_cheats.inflation_cost.been_used = true;
				}
				RecomputePrices();
				SetWindowDirty(WindowClass::Cheat, 0);
			}
			return CommandCost();

		case CHT_INFLATION_COST:
			if (flags.Test(DoCommandFlag::Execute)) {
				_cheats.inflation_cost.been_used = true;
				_economy.inflation_prices = Clamp<uint64_t>(value, 1 << 16, MAX_INFLATION);
				if (_economy.inflation_payment > _economy.inflation_prices) {
					_economy.inflation_payment = _economy.inflation_prices;
					_cheats.inflation_income.been_used = true;
				}
				RecomputePrices();
				SetWindowDirty(WindowClass::Cheat, 0);
			}
			return CommandCost();

		case CHT_STATION_RATING:
			cht = &_cheats.station_rating;
			break;

		case CHT_TOWN_RATING:
			cht = &_cheats.town_rating;
			break;

		default:
			return CMD_ERROR;
	}
	if (flags.Test(DoCommandFlag::Execute)) {
		cht->value = value;
		cht->been_used = true;
		SetWindowDirty(WindowClass::Cheat, 0);

		if (cheat == CHT_STATION_RATING) {
			extern void UpdateAllStationRatings();
			UpdateAllStationRatings();
		}
		if (cheat == CHT_TOWN_RATING) {
			extern void UpdateAllTownRatings();
			UpdateAllTownRatings();
		}
	}
	return CommandCost();
}

/**
 * Change the bank bank balance of a company by inserting or removing money without affecting the loan.
 * @param flags operation to perform
 * @param tile tile to show text effect on (if not 0)
 * @param delta the amount of money to receive (if positive), or spend (if negative)
 * @param company the company ID.
 * @param expenses_type the expenses type which should register the cost/income @see ExpensesType.
 * @return zero cost or an error
 */
CommandCost CmdChangeBankBalance(DoCommandFlags flags, TileIndex tile, Money delta, CompanyID company, ExpensesType expenses_type)
{
	if (!Company::IsValidID(company)) return CMD_ERROR;
	if (expenses_type >= ExpensesType::End) return CMD_ERROR;
	if (_current_company != OWNER_DEITY) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) {
		/* Change company bank balance of company. */
		SubtractMoneyFromCompany(company, CommandCost(expenses_type, -delta));

		if (tile != 0) {
			ShowCostOrIncomeAnimation(TileX(tile) * TILE_SIZE, TileY(tile) * TILE_SIZE, GetTilePixelZ(tile), -delta);
		}
	}

	/* This command doesn't cost anything for deity. */
	CommandCost zero_cost(expenses_type);
	return zero_cost;
}

/**
 * Transfer funds (money) from one company to another.
 * To prevent abuse in multiplayer games you can only send money to other
 * companies if you have paid off your loan (either explicitly, or implicitly
 * given the fact that you have more money than loan).
 * @param flags operation to perform
 * @param money the amount of money to transfer; max 20.000.000
 * @param dest_company the company to transfer the money to
 * @return the cost of this operation or an error
 */
CommandCost CmdGiveMoney(DoCommandFlags flags, Money money, CompanyID dest_company)
{
	if (!_settings_game.economy.give_money) return CMD_ERROR;

	const Company *c = Company::Get(_current_company);
	CommandCost amount(ExpensesType::Other, money);

	/* You can only transfer funds that is in excess of your loan */
	if (c->money - c->current_loan < amount.GetCost() || amount.GetCost() < 0) return CommandCost(STR_ERROR_INSUFFICIENT_FUNDS);
	if (!Company::IsValidID(dest_company)) return CMD_ERROR;

	if (flags.Test(DoCommandFlag::Execute)) {
		/* Add money to company */
		SubtractMoneyFromCompany(dest_company, CommandCost(ExpensesType::Other, -amount.GetCost()));
	}

	/* Subtract money from local-company */
	return amount;
}
