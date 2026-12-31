/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_gui.h Dialogs to configure an auction. */

#ifndef INFRASTRUCTURE_SALE_GUI_H
#define INFRASTRUCTURE_SALE_GUI_H

#include "economy_type.h"
#include "strings_type.h"
#include "window_type.h"

struct Window;

/** The terms of an auction, as chosen by the player. */
struct AuctionTerms {
	Money reserve = 0;   ///< The reserve price.
	uint8_t minutes = 0; ///< The duration in minutes of real time.
};

/** The sequence of dialogs to choose the terms of an auction: the reserve price, and then the duration. */
class AuctionTermsDialog {
	enum class Stage : uint8_t {
		Inactive, ///< Not showing any dialog.
		Opening,  ///< Replacing one dialog with the next one.
		Reserve,  ///< Asking for the reserve price.
		Duration, ///< Asking for the duration.
	};

	Stage stage = Stage::Inactive;
	Money reserve = 0;

	void ShowDuration(Window *parent);

public:
	bool IsActive() const { return this->stage != Stage::Inactive; }
	void Show(Window *parent, Money value);
	std::optional<AuctionTerms> OnQueryTextFinished(Window *parent, const std::optional<std::string> &str, StringID error);
};

#endif /* INFRASTRUCTURE_SALE_GUI_H */
