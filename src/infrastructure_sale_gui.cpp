/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file infrastructure_sale_gui.cpp GUI for selling infrastructure to, and buying infrastructure from, other companies. */

#include "stdafx.h"
#include "infrastructure_sale_cmd.h"
#include "infrastructure_sale_func.h"
#include "infrastructure_sale_gui.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "company_manager_face.h"
#include "currency_func.h"
#include "error.h"
#include "group.h"
#include "group_gui.h"
#include "gui.h"
#include "sound_func.h"
#include "strings_func.h"
#include "textbuf_gui.h"
#include "vehicle_base.h"
#include "vehicle_gui.h"
#include "tilehighlight_func.h"
#include "viewport_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"
#include "core/format.hpp"
#include "core/string_consumer.hpp"
#include "network/network.h"
#include "timer/timer.h"
#include "timer/timer_window.h"

#include "widgets/company_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

/** GUI information about a type of infrastructure. */
struct InfrastructureSaleTypeInfo {
	StringID name;   ///< Name of the type.
	SpriteID sprite; ///< Sprite of the toggle button.
};

/** Information about each #InfrastructureSaleType. */
static constexpr InfrastructureSaleTypeInfo _infrastructure_sale_type_info[] = {
	{STR_LAI_RAIL_DESCRIPTION_TRACK,                  SPR_IMG_AUTORAIL},      // Track
	{STR_LAI_RAIL_DESCRIPTION_TRAIN_DEPOT,            SPR_IMG_DEPOT_RAIL},    // RailDepot
	{STR_LAI_STATION_DESCRIPTION_RAILROAD_STATION,    SPR_IMG_RAIL_STATION},  // RailStation
	{STR_LAI_STATION_DESCRIPTION_WAYPOINT,            SPR_IMG_WAYPOINT},      // Waypoint
	{STR_LAI_ROAD_DESCRIPTION_ROAD,                   SPR_IMG_AUTOROAD},      // Road
	{STR_LAI_ROAD_DESCRIPTION_ROAD_VEHICLE_DEPOT,     SPR_IMG_ROAD_DEPOT},    // RoadDepot
	{STR_LAI_STATION_DESCRIPTION_BUS_STATION,         SPR_IMG_BUS_STATION},   // BusStation
	{STR_LAI_STATION_DESCRIPTION_TRUCK_LOADING_AREA,  SPR_IMG_TRUCK_BAY},     // LorryStation
	{STR_LAI_WATER_DESCRIPTION_CANAL,                 SPR_IMG_BUILD_CANAL},   // Canal
	{STR_LAI_WATER_DESCRIPTION_SHIP_DEPOT,            SPR_IMG_SHIP_DEPOT},    // ShipDepot
	{STR_LAI_STATION_DESCRIPTION_SHIP_DOCK,           SPR_IMG_SHIP_DOCK},     // Dock
	{STR_LAI_STATION_DESCRIPTION_AIRPORT,             SPR_IMG_AIRPORT},       // Airport
};
static_assert(std::size(_infrastructure_sale_type_info) == to_underlying(InfrastructureSaleType::End));
static_assert(WID_SI_END - WID_SI_BEGIN == to_underlying(InfrastructureSaleType::End));

/** Types of infrastructure currently selected in the toolbar, this is kept when the toolbar is closed. */
static InfrastructureSaleTypes _selected_sale_types = InfrastructureSaleTypes{}.Set();

/**
 * Can the local company currently start an auction of vehicles?
 * This doesn't check whether infrastructure sharing is enabled.
 * @return True if auctions of vehicles are available.
 */
bool CanLocalCompanySellVehicles()
{
	return _networking && _settings_game.economy.vehicle_sale && Company::IsValidID(_local_company);
}

/**
 * Can the local company currently offer infrastructure for sale?
 * @return True if this is a multiplayer game, the setting is enabled, and the player is not a spectator.
 */
bool CanLocalCompanySellInfrastructure()
{
	return _networking && _settings_game.economy.infrastructure_sale && Company::IsValidID(_local_company);
}

/**
 * Get a list of what is being sold, with one type of infrastructure per line.
 * @param survey The infrastructure being sold.
 * @return The list.
 */
static std::string GetSaleSummary(const InfrastructureSaleSurvey &survey)
{
	std::string result;
	for (size_t i = 0; i < survey.counts.size(); i++) {
		if (survey.counts[i] == 0) continue;
		if (!result.empty()) result += '\n';
		result += GetString(STR_SELL_INFRASTRUCTURE_ITEM, _infrastructure_sale_type_info[i].name, GetString(STR_CONFIG_SETTING_TILE_LENGTH, survey.counts[i]));
	}
	return result;
}

/**
 * Ask the player for an amount of money.
 * @param value The initial value.
 * @param caption The caption of the query.
 * @param parent The window which receives the result.
 */
static void ShowMoneyQuery(Money value, StringID caption, Window *parent)
{
	/* Accept the initial value too, otherwise leaving it unchanged is the same as cancelling. */
	ShowQueryString(fmt::format("{}", (value * GetCurrency().rate).base()), caption, 30, parent, CS_NUMERAL, QueryStringFlag::AcceptUnchanged);
}

/**
 * Parse the result of #ShowMoneyQuery.
 * @param str The text entered by the player, if any.
 * @return The amount of money, if valid.
 */
static std::optional<Money> ParseMoneyQuery(const std::optional<std::string> &str)
{
	if (!str.has_value()) return std::nullopt;
	auto value = ParseInteger<uint64_t>(*str, 10, true);
	if (!value.has_value()) return std::nullopt;
	return Money{ClampTo<int64_t>(*value / GetCurrency().rate)};
}

/**
 * Show the first dialog.
 * @param parent The window which receives the result, its OnQueryTextFinished must call that of this.
 * @param value The estimated value, this is the initial reserve price.
 */
void AuctionTermsDialog::Show(Window *parent, Money value)
{
	/* Opening a dialog closes any other, ignore the result of that. */
	this->stage = Stage::Opening;
	ShowMoneyQuery(value, STR_SELL_INFRASTRUCTURE_RESERVE_CAPTION, parent);
	this->stage = Stage::Reserve;
}

/**
 * Show the dialog for the duration.
 * @param parent The window which receives the result.
 */
void AuctionTermsDialog::ShowDuration(Window *parent)
{
	this->stage = Stage::Opening;
	ShowQueryString(fmt::format("{}", DEFAULT_AUCTION_MINUTES), STR_SELL_INFRASTRUCTURE_DURATION_CAPTION, 3, parent, CS_NUMERAL, QueryStringFlag::AcceptUnchanged);
	this->stage = Stage::Duration;
}

/**
 * Handle the result of a dialog, and show the next one.
 * @param parent The window which receives the result.
 * @param str The text which was entered, if any.
 * @param error The title of any error message.
 * @return The terms, if these are now complete.
 */
std::optional<AuctionTerms> AuctionTermsDialog::OnQueryTextFinished(Window *parent, const std::optional<std::string> &str, StringID error)
{
	switch (this->stage) {
		case Stage::Reserve: {
			std::optional<Money> value = ParseMoneyQuery(str);
			if (!value.has_value()) break;
			this->reserve = *value;
			this->ShowDuration(parent);
			return std::nullopt;
		}

		case Stage::Duration: {
			if (!str.has_value()) break;
			auto minutes = ParseInteger<uint8_t>(*str);
			if (!minutes.has_value() || !IsInsideMM(*minutes, MIN_AUCTION_MINUTES, MAX_AUCTION_MINUTES + 1)) {
				/* Ask again. */
				ShowErrorMessage(GetEncodedString(error), GetEncodedString(STR_SELL_INFRASTRUCTURE_DURATION_CAPTION), WarningLevel::Info);
				this->ShowDuration(parent);
				return std::nullopt;
			}
			this->stage = Stage::Inactive;
			return AuctionTerms{this->reserve, *minutes};
		}

		default:
			return std::nullopt;
	}

	/* The dialog was cancelled. */
	this->stage = Stage::Inactive;
	return std::nullopt;
}

/** Toolbar to select which types of infrastructure to offer for sale, and in which area. */
struct SellInfrastructureToolbarWindow : Window {
	AuctionTermsDialog terms_dialog{}; ///< Dialogs for the reserve price and the duration.
	TileIndex start_tile = INVALID_TILE; ///< Start of the area to offer for sale, when asking for confirmation.
	TileIndex end_tile = INVALID_TILE;   ///< End of the area to offer for sale, when asking for confirmation.
	bool diagonal = false;               ///< Whether the area is a diagonal rectangle, when asking for confirmation.
	InfrastructureSaleTypes types{};     ///< Types to offer for sale, when asking for confirmation.
	Money value = 0;                     ///< Estimated value of the infrastructure, when asking for confirmation.

	SellInfrastructureToolbarWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc)
	{
		this->InitNested(window_number);
		this->owner = _local_company;
	}

	/** Activate the tool to select an area, if it isn't active already. */
	void StartSelectingArea()
	{
		if (this->IsWidgetLowered(WID_SI_SELECT_AREA)) return;
		SetObjectToPlaceWnd(SPR_CURSOR_MOUSE, PAL_NONE, HT_RECT | HT_DIAGONAL, this);
		SetMouseCursorWithIcon(SPR_IMG_COMPANY_FINANCE);
		this->LowerWidget(WID_SI_SELECT_AREA);
		this->SetWidgetDirty(WID_SI_SELECT_AREA);
	}

	static bool IsTypeWidget(WidgetID widget) { return widget >= WID_SI_BEGIN && widget < WID_SI_END; }
	static InfrastructureSaleType GetTypeOfWidget(WidgetID widget) { return static_cast<InfrastructureSaleType>(widget - WID_SI_BEGIN); }

	void UpdateButtons()
	{
		for (WidgetID i = WID_SI_BEGIN; i < WID_SI_END; i++) {
			const InfrastructureSaleType type = GetTypeOfWidget(i);
			const bool allowed = IsInfrastructureSaleAllowed(type);
			this->SetWidgetDisabledState(i, !allowed);
			this->SetWidgetLoweredState(i, allowed && _selected_sale_types.Test(type));
		}
	}

	/**
	 * Get the types which are selected, and which can currently be sold.
	 * @return The types.
	 */
	static InfrastructureSaleTypes GetSelectedTypes()
	{
		InfrastructureSaleTypes result;
		for (InfrastructureSaleType type : _selected_sale_types.IterateSetBits()) {
			if (IsInfrastructureSaleAllowed(type)) result.Set(type);
		}
		return result;
	}

	void OnPaint() override
	{
		/* The infrastructure sharing settings may have changed. */
		this->UpdateButtons();
		this->DrawWidgets();
	}

	Point OnInitialPosition(int16_t sm_width, [[maybe_unused]] int16_t sm_height, [[maybe_unused]] int window_number) override
	{
		return GetToolbarAlignedWindowPosition(sm_width);
	}

	bool OnTooltip([[maybe_unused]] Point pt, WidgetID widget, TooltipCloseCondition close_cond) override
	{
		if (!IsTypeWidget(widget)) return false;
		const InfrastructureSaleType type = GetTypeOfWidget(widget);
		const StringID name = _infrastructure_sale_type_info[to_underlying(type)].name;
		if (IsInfrastructureSaleAllowed(type)) {
			GuiShowTooltips(this, GetEncodedString(name), close_cond);
			return true;
		}

		/* Explain which infrastructure sharing setting is needed. */
		std::string vehicles;
		for (VehicleType vt : GetInfrastructureSaleVehicleTypes(type).IterateSetBits()) {
			if (!vehicles.empty()) vehicles += " / ";
			vehicles += GetString(STR_REPLACE_VEHICLE_TRAIN + to_underlying(vt));
		}
		GuiShowTooltips(this, GetEncodedString(STR_SELL_INFRASTRUCTURE_NEEDS_SHARING_TOOLTIP, name, vehicles), close_cond);
		return true;
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (IsTypeWidget(widget)) {
			_selected_sale_types.Flip(GetTypeOfWidget(widget));
			SndClickBeep();
			this->SetDirty();
		} else if (widget == WID_SI_SELECT_AREA) {
			if (this->IsWidgetLowered(WID_SI_SELECT_AREA)) {
				ResetObjectToPlace();
				return;
			}
			this->StartSelectingArea();
		}
	}

	void OnPlaceObject([[maybe_unused]] Point pt, TileIndex tile) override
	{
		VpStartPlaceSizing(tile, VPM_X_AND_Y, DDSP_SELL_INFRASTRUCTURE);
	}

	void OnPlaceDrag(ViewportPlaceMethod select_method, [[maybe_unused]] ViewportDragDropSelectionProcess select_proc, Point pt) override
	{
		VpSelectTilesWithMethod(pt.x, pt.y, select_method);
	}

	void OnPlaceMouseUp([[maybe_unused]] ViewportPlaceMethod select_method, ViewportDragDropSelectionProcess select_proc, Point pt, TileIndex start_tile, TileIndex end_tile) override
	{
		if (pt.x == -1 || select_proc != DDSP_SELL_INFRASTRUCTURE || !CanLocalCompanySellInfrastructure()) return;

		/* The tool stays active after starting an auction, so don't ask for the terms of another one in vain. */
		if (GetInfrastructureSaleOffer(_local_company).IsActive()) {
			ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_SELL_INFRASTRUCTURE), GetEncodedString(STR_ERROR_SELL_INFRASTRUCTURE_ALREADY_OFFERED), WarningLevel::Info);
			return;
		}

		const InfrastructureSaleTypes types = GetSelectedTypes();
		const bool diagonal = IsCtrlPressed();
		const InfrastructureSaleSurvey survey = SurveyInfrastructureForSale(_local_company, {start_tile, end_tile, diagonal}, types);
		if (survey.IsEmpty()) {
			ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_SELL_INFRASTRUCTURE), GetEncodedString(STR_ERROR_SELL_INFRASTRUCTURE_NOTHING), WarningLevel::Info);
			return;
		}

		/* Abandon configuring the auction of a previously selected area. */
		if (this->terms_dialog.IsActive()) CloseWindowByClass(WindowClass::QueryString);

		this->start_tile = start_tile;
		this->end_tile = end_tile;
		this->diagonal = diagonal;
		this->types = types;
		this->value = survey.value;
		ShowQuery(
			GetEncodedString(STR_SELL_INFRASTRUCTURE_CAPTION),
			GetEncodedString(STR_SELL_INFRASTRUCTURE_QUERY_TEXT, survey.value, GetSaleSummary(survey)),
			this, ConfirmCallback);
	}

	/**
	 * Callback of the query to confirm offering infrastructure for sale, this then asks for the reserve price.
	 * @param w The toolbar.
	 * @param confirmed Whether the player confirmed the offer.
	 */
	static void ConfirmCallback(Window *w, bool confirmed)
	{
		if (!confirmed || !CanLocalCompanySellInfrastructure()) return;
		auto *toolbar = static_cast<SellInfrastructureToolbarWindow *>(w);
		toolbar->terms_dialog.Show(w, toolbar->value);
	}

	void OnQueryTextFinished(std::optional<std::string> str) override
	{
		const std::optional<AuctionTerms> terms = this->terms_dialog.OnQueryTextFinished(this, str, STR_ERROR_CAN_T_SELL_INFRASTRUCTURE);
		if (!terms.has_value() || !CanLocalCompanySellInfrastructure()) return;
		Command<Commands::OfferInfrastructureForSale>::Post(STR_ERROR_CAN_T_SELL_INFRASTRUCTURE, this->start_tile, this->end_tile, this->diagonal, this->types, terms->reserve, terms->minutes);
	}

	void OnPlaceObjectAbort() override
	{
		this->RaiseWidget(WID_SI_SELECT_AREA);
		this->SetWidgetDirty(WID_SI_SELECT_AREA);
	}
};

/** Make the toggle buttons of the toolbar. */
static std::unique_ptr<NWidgetBase> MakeInfrastructureSaleTypeButtons()
{
	auto hor = std::make_unique<NWidgetHorizontal>();
	for (WidgetID i = WID_SI_BEGIN; i < WID_SI_END; i++) {
		auto leaf = std::make_unique<NWidgetLeaf>(WWT_IMGBTN, Colours::DarkGreen, i, WidgetData{.sprite = _infrastructure_sale_type_info[i - WID_SI_BEGIN].sprite}, STR_NULL);
		leaf->SetToolbarMinimalSize(1);
		leaf->SetFill(0, 1);
		hor->Add(std::move(leaf));
	}
	return hor;
}

static constexpr std::initializer_list<NWidgetPart> _nested_sell_infrastructure_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen), SetStringTip(STR_SELL_INFRASTRUCTURE_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidgetFunction(MakeInfrastructureSaleTypeButtons),
		NWidget(WWT_PANEL, Colours::DarkGreen), SetMinimalSize(4, 22), SetFill(1, 1), EndContainer(),
		NWidget(WWT_IMGBTN, Colours::DarkGreen, WID_SI_SELECT_AREA), SetToolbarMinimalSize(1), SetFill(0, 1), SetSpriteTip(SPR_IMG_COMPANY_FINANCE, STR_SELL_INFRASTRUCTURE_AREA_TOOLTIP),
	EndContainer(),
};

static WindowDesc _sell_infrastructure_desc(__FILE__, __LINE__,
	WindowPosition::Manual, "toolbar_sell_infrastructure", 0, 0,
	WindowClass::SellInfrastructureToolbar, WindowClass::None,
	WindowDefaultFlag::Construction,
	_nested_sell_infrastructure_widgets
);

/** Show the toolbar to sell infrastructure, with the tool to select an area already active. */
void ShowSellInfrastructureToolbar()
{
	if (!CanLocalCompanySellInfrastructure()) return;
	auto *w = AllocateWindowDescFront<SellInfrastructureToolbarWindow, true>(_sell_infrastructure_desc, 0);
	if (w != nullptr) w->StartSelectingArea();
}

/**
 * Get the time remaining of an auction, in minutes and seconds of real time.
 * @param offer The auction.
 * @return The formatted time.
 */
static std::string FormatTimeRemaining(const InfrastructureSaleOffer &offer)
{
	const uint seconds = CeilDiv(offer.timeout * MILLISECONDS_PER_TICK, 1000);
	return fmt::format("{}:{:02}", seconds / 60, seconds % 60);
}

/** Window showing the auction of infrastructure of a company, similar to #BuyCompanyWindow. */
struct BuyInfrastructureWindow : Window {
	static constexpr uint MAX_VEHICLE_ROWS = 6; ///< Largest number of vehicles to show without scrolling.

	const std::string summary; ///< Summary of what is on offer, this can't change during the auction.
	std::vector<VehicleID> vehicles{}; ///< Vehicles on offer, when this is an auction of vehicles.
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the list of vehicles.
	int line_height = 0; ///< Height of a row in the list of vehicles.

	BuyInfrastructureWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc), summary(MakeSummary(window_number))
	{
		this->CreateNestedTree();
		this->window_number = window_number;
		this->vscroll = this->GetScrollbar(WID_BI_SCROLLBAR);
		this->UpdateVehicles();
		this->GetWidget<NWidgetStacked>(WID_BI_SELECT_VEHICLES)->SetDisplayedPlane(this->GetOffer().IsVehicleSale() ? 0 : SZSP_HORIZONTAL);
		if (const Group *g = this->GetGroup(); g != nullptr) {
			this->GetWidget<NWidgetCore>(WID_BI_VEHICLES)->SetToolTip(STR_VEHICLE_LIST_TRAIN_LIST_TOOLTIP + to_underlying(g->vehicle_type));
		}
		this->UpdateAcceptButton();
		this->FinishInitNested(window_number);
		this->owner = _local_company;
	}

	/** Update the list of vehicles on offer. */
	void UpdateVehicles()
	{
		if (!this->GetOffer().IsVehicleSale()) return;
		std::vector<VehicleID> new_vehicles = GetVehiclesForSale(this->GetSeller(), this->GetOffer().group);
		if (new_vehicles == this->vehicles) return;
		this->vehicles = std::move(new_vehicles);
		this->vscroll->SetCount(this->vehicles.size());
		this->SetWidgetDirty(WID_BI_VEHICLES);
		this->SetWidgetDirty(WID_BI_SCROLLBAR);
		this->SetWidgetDirty(WID_BI_COUNT);
	}

	/**
	 * Only show the accept button to the seller when there is a bid.
	 * @return True if the visibility changed.
	 */
	bool UpdateAcceptButton()
	{
		const bool show = _local_company == this->GetSeller() && this->GetOffer().HasBid();
		return this->GetWidget<NWidgetStacked>(WID_BI_SELECT_ACCEPT)->SetDisplayedPlane(show ? 0 : SZSP_NONE);
	}

	/**
	 * Some data on this window has become invalid.
	 * @param data Information about the changed data.
	 * @param gui_scope Whether the call is done from GUI scope.
	 */
	void OnInvalidateData([[maybe_unused]] int data = 0, bool gui_scope = true) override
	{
		if (!gui_scope) return;
		this->UpdateVehicles();
		if (this->UpdateAcceptButton()) this->ReInit();
	}

	static std::string MakeSummary(CompanyID seller)
	{
		const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(seller);
		if (offer.IsVehicleSale()) {
			if (!Group::IsValidID(offer.group)) return {};
			return GetString(STR_GROUP_NAME, offer.group);
		}
		return GetSaleSummary(SurveyInfrastructureForSale(seller, offer.GetArea(), offer.types));
	}

	CompanyID GetSeller() const { return (CompanyID)this->window_number; }
	const InfrastructureSaleOffer &GetOffer() const { return GetInfrastructureSaleOffer(this->GetSeller()); }
	const Group *GetGroup() const { return Group::GetIfValid(this->GetOffer().group); }

	std::string GetDescription() const
	{
		StringID str = STR_BUY_INFRASTRUCTURE_MESSAGE;
		if (const Group *g = this->GetGroup(); g != nullptr) {
			switch (g->vehicle_type) {
				case VehicleType::Train: str = STR_BUY_VEHICLES_MESSAGE_TRAIN; break;
				case VehicleType::Road: str = STR_BUY_VEHICLES_MESSAGE_ROAD_VEHICLE; break;
				case VehicleType::Ship: str = STR_BUY_VEHICLES_MESSAGE_SHIP; break;
				case VehicleType::Aircraft: str = STR_BUY_VEHICLES_MESSAGE_AIRCRAFT; break;
				default: NOT_REACHED();
			}
		}
		return GetString(str, this->GetSeller(), this->summary);
	}

	/** Update the time remaining. */
	const IntervalTimer<TimerWindow> refresh_interval = {TimeType::Milliseconds(1000), [this](auto) {
		this->UpdateVehicles();
		if (this->UpdateAcceptButton()) this->ReInit(); // The local company may have changed.
		this->SetWidgetDirty(WID_BI_STATUS);
	}};

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		switch (widget) {
			case WID_BI_FACE:
				size = GetScaledSpriteSize(SPR_GRADIENT);
				break;

			case WID_BI_QUESTION:
				size.height = GetStringHeight(this->GetDescription(), size.width);
				break;

			case WID_BI_VEHICLES:
				this->line_height = GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.matrix.Vertical();
				fill.height = resize.height = this->line_height;
				size.height = this->line_height * Clamp<uint>(static_cast<uint>(this->vehicles.size()), 1, MAX_VEHICLE_ROWS);
				break;

			case WID_BI_COUNT:
				size.height = GetCharacterHeight(FontSize::Normal);
				break;

			case WID_BI_STATUS:
				size.height = GetCharacterHeight(FontSize::Normal) * 3;
				break;
		}
	}

	void OnResize() override
	{
		if (this->GetOffer().IsVehicleSale()) this->vscroll->SetCapacityFromWidget(this, WID_BI_VEHICLES);
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_BI_CAPTION) return GetString(STR_ERROR_MESSAGE_CAPTION_OTHER_COMPANY, this->GetSeller());
		return this->Window::GetWidgetString(widget, stringid);
	}

	bool OnTooltip([[maybe_unused]] Point pt, WidgetID widget, TooltipCloseCondition close_cond) override
	{
		if (widget != WID_BI_LOCATION || !this->GetOffer().IsVehicleSale()) return false;
		GuiShowTooltips(this, GetEncodedString(STR_BUY_VEHICLES_VIEW_TOOLTIP), close_cond);
		return true;
	}

	void OnPaint() override
	{
		/* The seller can cancel the auction instead of bidding. The space for both buttons is the same, so there is no need to resize the window. */
		const InfrastructureSaleOffer &offer = this->GetOffer();
		this->GetWidget<NWidgetStacked>(WID_BI_SELECT)->SetDisplayedPlane(_local_company == this->GetSeller() ? 1 : 0);
		this->SetWidgetDisabledState(WID_BI_BID, !Company::IsValidID(_local_company));
		this->SetWidgetDisabledState(WID_BI_CANCEL, offer.HasBid());
		this->DrawWidgets();
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case WID_BI_FACE: {
				const Company *c = Company::Get(this->GetSeller());
				DrawCompanyManagerFace(c->face, c->colour, r);
				break;
			}

			case WID_BI_QUESTION:
				DrawStringMultiLine(r, this->GetDescription(), TextColour::FromString, {AlignmentH::Centre, AlignmentV::Middle});
				break;

			case WID_BI_VEHICLES: {
				Rect row = r.WithHeight(this->line_height);
				auto [first, last] = this->vscroll->GetVisibleRangeIterators(this->vehicles);
				for (auto it = first; it != last; ++it) {
					/* The vehicle may have been removed since the list was updated. */
					if (const Vehicle *v = Vehicle::GetIfValid(*it); v != nullptr && v->IsPrimaryVehicle()) {
						DrawString(row.Shrink(WidgetDimensions::scaled.matrix), GetString(STR_VEHICLE_NAME, v->index), TextColour::White);
					}
					row = row.Translate(0, this->line_height);
				}
				break;
			}

			case WID_BI_COUNT:
				DrawString(r, GetString(STR_BUY_VEHICLES_COUNT, this->vehicles.size()), TextColour::White, AlignmentH::Centre);
				break;

			case WID_BI_STATUS: {
				const InfrastructureSaleOffer &offer = this->GetOffer();
				int y = r.top;
				auto draw_line = [&](const std::string &str) {
					DrawString(r.left, r.right, y, str, TextColour::FromString, AlignmentH::Centre);
					y += GetCharacterHeight(FontSize::Normal);
				};

				draw_line(GetString(STR_BUY_INFRASTRUCTURE_RESERVE, offer.reserve));
				if (offer.HasBid()) {
					draw_line(GetString(STR_BUY_INFRASTRUCTURE_HIGHEST_BID, offer.bid, offer.bidder));
				} else {
					draw_line(GetString(STR_BUY_INFRASTRUCTURE_NO_BIDS));
				}
				draw_line(GetString(STR_BUY_INFRASTRUCTURE_TIME, FormatTimeRemaining(offer)));
				break;
			}
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_BI_LOCATION: {
				if (this->GetOffer().IsVehicleSale()) {
					const Group *g = Group::GetIfValid(this->GetOffer().group);
					if (g != nullptr) ShowCompanyGroup(this->GetSeller(), g->vehicle_type, g->index);
					break;
				}
				const TileIndex start = this->GetOffer().start_tile;
				const TileIndex end = this->GetOffer().end_tile;
				const TileIndex tile = TileXY((TileX(start) + TileX(end)) / 2, (TileY(start) + TileY(end)) / 2);
				if (IsCtrlPressed()) {
					ShowExtraViewportWindow(tile);
				} else {
					ScrollMainWindowToTile(tile);
				}
				break;
			}

			case WID_BI_VEHICLES: {
				auto it = this->vscroll->GetScrolledItemFromWidget(this->vehicles, pt.y, this, WID_BI_VEHICLES);
				if (it == this->vehicles.end()) break;
				const Vehicle *v = Vehicle::GetIfValid(*it);
				if (v != nullptr && v->IsPrimaryVehicle()) ShowVehicleViewWindow(v);
				break;
			}

			case WID_BI_BID:
				/* Suggest a bid which meets the reserve price, but lower bids are also possible. */
				ShowMoneyQuery(std::max(this->GetOffer().GetMinimumBid(), this->GetOffer().reserve), STR_BUY_INFRASTRUCTURE_BID_CAPTION, this);
				break;

			case WID_BI_CANCEL:
				/* The window is closed when the auction is cancelled. */
				Command<Commands::CancelInfrastructureSale>::Post(STR_ERROR_CAN_T_CANCEL_INFRASTRUCTURE_SALE, this->GetOffer().layout);
				break;

			case WID_BI_ACCEPT:
				/* The window is closed when the infrastructure is sold. */
				Command<Commands::AcceptInfrastructureBid>::Post(STR_ERROR_CAN_T_ACCEPT_INFRASTRUCTURE_BID, this->GetOffer().bid, this->GetOffer().layout);
				break;
		}
	}

	void OnQueryTextFinished(std::optional<std::string> str) override
	{
		std::optional<Money> bid = ParseMoneyQuery(str);
		if (!bid.has_value()) return;
		Command<Commands::BidForInfrastructure>::Post(this->GetOffer().IsVehicleSale() ? STR_ERROR_CAN_T_BUY_VEHICLES : STR_ERROR_CAN_T_BUY_INFRASTRUCTURE, this->GetSeller(), *bid, this->GetOffer().layout);
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_buy_infrastructure_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::LightBlue),
		NWidget(WWT_CAPTION, Colours::LightBlue, WID_BI_CAPTION),
		NWidget(WWT_PUSHIMGBTN, Colours::LightBlue, WID_BI_LOCATION), SetAspect(WidgetDimensions::ASPECT_LOCATION), SetSpriteTip(SPR_GOTO_LOCATION, STR_BUY_INFRASTRUCTURE_LOCATION_TOOLTIP),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::LightBlue),
		NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_wide, 0), SetPadding(WidgetDimensions::unscaled.modalpopup),
			NWidget(NWID_HORIZONTAL), SetPIP(0, WidgetDimensions::unscaled.hsep_wide, 0),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_BI_FACE), SetFill(0, 1),
				NWidget(WWT_EMPTY, Colours::Invalid, WID_BI_QUESTION), SetMinimalSize(240, 0), SetFill(1, 1),
			EndContainer(),
			NWidget(NWID_SELECTION, Colours::Invalid, WID_BI_SELECT_VEHICLES),
				NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_normal, 0),
					NWidget(NWID_HORIZONTAL),
						NWidget(WWT_MATRIX, Colours::LightBlue, WID_BI_VEHICLES), SetMatrixDataTip(1, 0), SetFill(1, 0), SetScrollbar(WID_BI_SCROLLBAR),
						NWidget(NWID_VSCROLLBAR, Colours::LightBlue, WID_BI_SCROLLBAR),
					EndContainer(),
					NWidget(WWT_EMPTY, Colours::Invalid, WID_BI_COUNT), SetFill(1, 0),
				EndContainer(),
			EndContainer(),
			NWidget(WWT_EMPTY, Colours::Invalid, WID_BI_STATUS), SetFill(1, 0),
			NWidget(NWID_HORIZONTAL), SetPIP(100, WidgetDimensions::unscaled.hsep_wide, 100),
				NWidget(NWID_SELECTION, Colours::Invalid, WID_BI_SELECT),
					NWidget(WWT_PUSHTXTBTN, Colours::LightBlue, WID_BI_BID), SetMinimalSize(60, 12), SetStringTip(STR_BUY_INFRASTRUCTURE_BID_BUTTON, STR_BUY_INFRASTRUCTURE_BID_TOOLTIP), SetFill(1, 0),
					NWidget(WWT_PUSHTXTBTN, Colours::LightBlue, WID_BI_CANCEL), SetMinimalSize(60, 12), SetStringTip(STR_SELL_INFRASTRUCTURE_CANCEL_BUTTON, STR_SELL_INFRASTRUCTURE_CANCEL_TOOLTIP), SetFill(1, 0),
				EndContainer(),
			EndContainer(),
			NWidget(NWID_SELECTION, Colours::Invalid, WID_BI_SELECT_ACCEPT),
				NWidget(NWID_HORIZONTAL), SetPIP(100, WidgetDimensions::unscaled.hsep_wide, 100),
					NWidget(WWT_PUSHTXTBTN, Colours::LightBlue, WID_BI_ACCEPT), SetMinimalSize(60, 12), SetStringTip(STR_SELL_INFRASTRUCTURE_ACCEPT_BUTTON, STR_SELL_INFRASTRUCTURE_ACCEPT_TOOLTIP), SetFill(1, 0),
				EndContainer(),
			EndContainer(),
		EndContainer(),
	EndContainer(),
};

/** Window definition for the window to bid for infrastructure. */
static WindowDesc _buy_infrastructure_desc(__FILE__, __LINE__,
	WindowPosition::Automatic, nullptr, 0, 0,
	WindowClass::BuyInfrastructure, WindowClass::None,
	{},
	_nested_buy_infrastructure_widgets
);

/**
 * Show the auction of infrastructure of a company.
 * @param seller The company selling the infrastructure.
 */
void ShowBuyInfrastructureDialog(CompanyID seller)
{
	if (!GetInfrastructureSaleOffer(seller).IsActive()) return;
	AllocateWindowDescFront<BuyInfrastructureWindow>(_buy_infrastructure_desc, seller);
}

/** Window with a list of the active auctions of all companies. */
struct ActiveAuctionsWindow : Window {
	static constexpr uint DEFAULT_ROWS = 6; ///< Number of rows to show by default.

	std::vector<CompanyID> sellers{}; ///< Companies which currently have an auction.
	Scrollbar *vscroll = nullptr; ///< Scrollbar of the list.
	int line_height = 0; ///< Height of a row in the list.

	ActiveAuctionsWindow(WindowDesc &desc, WindowNumber window_number) : Window(desc)
	{
		this->CreateNestedTree();
		this->vscroll = this->GetScrollbar(WID_AA_SCROLLBAR);
		this->UpdateList();
		this->FinishInitNested(window_number);
	}

	void UpdateList()
	{
		this->sellers.clear();
		for (const Company *c : Company::Iterate()) {
			if (GetInfrastructureSaleOffer(c->index).IsActive()) this->sellers.push_back(c->index);
		}
		this->vscroll->SetCount(this->sellers.size());
	}

	/** Update the times remaining. */
	const IntervalTimer<TimerWindow> refresh_interval = {TimeType::Milliseconds(1000), [this](auto) {
		this->SetWidgetDirty(WID_AA_LIST);
	}};

	/**
	 * Some data on this window has become invalid.
	 * @param data Information about the changed data.
	 * @param gui_scope Whether the call is done from GUI scope.
	 */
	void OnInvalidateData([[maybe_unused]] int data = 0, bool gui_scope = true) override
	{
		if (gui_scope) this->UpdateList();
	}

	static std::string GetDescription(CompanyID seller, const InfrastructureSaleOffer &offer)
	{
		if (!offer.IsVehicleSale()) return GetString(STR_ACTIVE_AUCTIONS_INFRASTRUCTURE, seller);
		const Group *g = Group::GetIfValid(offer.group);
		if (g == nullptr) return {};
		StringID str;
		switch (g->vehicle_type) {
			case VehicleType::Train: str = STR_ACTIVE_AUCTIONS_VEHICLES_TRAIN; break;
			case VehicleType::Road: str = STR_ACTIVE_AUCTIONS_VEHICLES_ROAD_VEHICLE; break;
			case VehicleType::Ship: str = STR_ACTIVE_AUCTIONS_VEHICLES_SHIP; break;
			case VehicleType::Aircraft: str = STR_ACTIVE_AUCTIONS_VEHICLES_AIRCRAFT; break;
			default: NOT_REACHED();
		}
		return GetString(str, seller, GetString(STR_GROUP_NAME, g->index));
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget != WID_AA_LIST) return;
		this->line_height = GetCharacterHeight(FontSize::Normal) + WidgetDimensions::scaled.matrix.Vertical();
		fill.height = resize.height = this->line_height;
		size.height = this->line_height * DEFAULT_ROWS;
	}

	void OnResize() override
	{
		this->vscroll->SetCapacityFromWidget(this, WID_AA_LIST);
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_AA_LIST) return;

		Rect row = r.WithHeight(this->line_height);
		if (this->sellers.empty()) {
			DrawString(row.Shrink(WidgetDimensions::scaled.matrix), STR_STATION_LIST_NONE);
			return;
		}

		const bool rtl = _current_text_dir == TD_RTL;
		const int time_width = GetStringBoundingBox("00:00").width;
		auto [first, last] = this->vscroll->GetVisibleRangeIterators(this->sellers);
		for (auto it = first; it != last; ++it) {
			/* The auction may have ended since the list was updated. */
			const InfrastructureSaleOffer &offer = GetInfrastructureSaleOffer(*it);
			if (Company::IsValidID(*it) && offer.IsActive()) {
				const Rect text = row.Shrink(WidgetDimensions::scaled.matrix);
				DrawString(text.Indent(time_width + WidgetDimensions::scaled.hsep_wide, !rtl), GetDescription(*it, offer), TextColour::White);
				DrawString(text.WithWidth(time_width, !rtl), FormatTimeRemaining(offer), TextColour::White, AlignmentH::End);
			}
			row = row.Translate(0, this->line_height);
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget != WID_AA_LIST) return;
		auto it = this->vscroll->GetScrolledItemFromWidget(this->sellers, pt.y, this, WID_AA_LIST);
		if (it != this->sellers.end()) ShowBuyInfrastructureDialog(*it);
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_active_auctions_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey), SetStringTip(STR_ACTIVE_AUCTIONS_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_MATRIX, Colours::Grey, WID_AA_LIST), SetMinimalSize(400, 0), SetMatrixDataTip(1, 0), SetFill(1, 0), SetResize(1, 0), SetScrollbar(WID_AA_SCROLLBAR),
		NWidget(NWID_VERTICAL),
			NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_AA_SCROLLBAR),
			NWidget(WWT_RESIZEBOX, Colours::Grey),
		EndContainer(),
	EndContainer(),
};

/** Window definition for the list of active auctions. */
static WindowDesc _active_auctions_desc(__FILE__, __LINE__,
	WindowPosition::Automatic, "list_active_auctions", 0, 0,
	WindowClass::ActiveAuctions, WindowClass::None,
	{},
	_nested_active_auctions_widgets
);

/** Show the list of the active auctions of all companies. */
void ShowActiveAuctions()
{
	AllocateWindowDescFront<ActiveAuctionsWindow>(_active_auctions_desc, 0);
}
