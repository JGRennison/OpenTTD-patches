/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file tbtr_template_gui_create.cpp Template-based train replacement: template creation GUI. */

#include "stdafx.h"

#include "gfx_func.h"
#include "direction_type.h"

#include "strings_func.h"
#include "window_func.h"
#include "company_func.h"
#include "window_gui.h"
#include "settings_func.h"
#include "core/geometry_func.hpp"
#include "table/sprites.h"
#include "table/strings.h"
#include "viewport_func.h"
#include "window_func.h"
#include "gui.h"
#include "textbuf_gui.h"
#include "command_func.h"
#include "depot_base.h"
#include "vehicle_gui.h"
#include "spritecache.h"
#include "strings_func.h"
#include "window_func.h"
#include "vehicle_func.h"
#include "company_func.h"
#include "tilehighlight_func.h"
#include "window_gui.h"
#include "vehiclelist.h"
#include "order_backup.h"
#include "group.h"
#include "company_base.h"
#include "train.h"
#include "newgrf_debug.h"
#include "core/backup_type.hpp"

#include "tbtr_template_gui_create.h"
#include "tbtr_template_vehicle.h"
#include "tbtr_template_vehicle_cmd.h"
#include "tbtr_template_vehicle_func.h"

#include "safeguards.h"

class TemplateReplaceWindow;

/* Some space in front of the virtual train in the matrix */
static constexpr uint16_t TRAIN_FRONT_SPACE = 16;

enum TemplateReplaceCreateWindowWidgets : WidgetID {
	TCW_CAPTION,
	TCW_NEW_TMPL_PANEL,
	TCW_INFO_PANEL,
	TCW_SCROLLBAR_H_NEW_TMPL,
	TCW_SCROLLBAR_V_NEW_TMPL,
	TCW_SELL_TMPL,
	TCW_NEW,
	TCW_OK,
	TCW_CANCEL,
	TCW_REFIT,
	TCW_CLONE,
};

static constexpr NWidgetPart _template_create_window_widgets[] = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, TCW_CAPTION), SetStringTip(STR_TMPL_CREATEGUI_TITLE, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS),
		NWidget(WWT_DEBUGBOX, Colours::Grey),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(NWID_VERTICAL),
			NWidget(WWT_PANEL, Colours::Grey, TCW_NEW_TMPL_PANEL), SetMinimalSize(250, 30), SetResize(1, 0), SetScrollbar(TCW_SCROLLBAR_H_NEW_TMPL), SetToolTip(STR_DEPOT_TRAIN_LIST_TOOLTIP), EndContainer(),
			NWidget(WWT_PANEL, Colours::Grey, TCW_INFO_PANEL), SetMinimalSize(250, 100), SetResize(1, 1), SetScrollbar(TCW_SCROLLBAR_V_NEW_TMPL), EndContainer(),
			NWidget(NWID_HSCROLLBAR, Colours::Grey, TCW_SCROLLBAR_H_NEW_TMPL),
		EndContainer(),
		NWidget(WWT_IMGBTN, Colours::Grey, TCW_SELL_TMPL), SetMinimalSize(40, 40), SetResize(0, 1), SetFill(0, 1),
		NWidget(NWID_VSCROLLBAR, Colours::Grey, TCW_SCROLLBAR_V_NEW_TMPL),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, TCW_OK),     SetMinimalSize(52, 12), SetResize(1, 0), SetFill(1, 0), SetStringTip(STR_TMPL_CONFIRM,          STR_TMPL_CONFIRM),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, TCW_NEW),    SetMinimalSize(52, 12), SetResize(1, 0), SetFill(1, 0), SetStringTip(STR_TMPL_NEW,              STR_TMPL_NEW),
		NWidget(WWT_TEXTBTN,    Colours::Grey, TCW_CLONE),  SetMinimalSize(52, 12), SetResize(1, 0), SetFill(1, 0), SetStringTip(STR_TMPL_CREATE_CLONE_VEH, STR_TMPL_CREATE_CLONE_VEH),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, TCW_REFIT),  SetMinimalSize(52, 12), SetResize(1, 0), SetFill(1, 0), SetStringTip(STR_TMPL_REFIT,            STR_TMPL_REFIT),
		NWidget(WWT_PUSHTXTBTN, Colours::Grey, TCW_CANCEL), SetMinimalSize(52, 12), SetResize(1, 0), SetFill(1, 0), SetStringTip(STR_TMPL_CANCEL,           STR_TMPL_CANCEL),
		NWidget(WWT_RESIZEBOX,  Colours::Grey),
	EndContainer(),
};

static WindowDesc _template_create_window_desc(__FILE__, __LINE__,
	WindowPosition::Automatic,                       // window position
	"template_create",              // const char* ini_key
	456, 100,                       // window size
	WindowClass::TemplateReplacementCreateTemplate,             // window class
	WindowClass::TemplateReplacementGuiMain,            // parent window class
	WindowDefaultFlag::Construction,// window flags
	_template_create_window_widgets
);

static void TrainDepotMoveVehicle(const Vehicle *wagon, VehicleID sel, const Vehicle *head)
{
	const Vehicle *v = Vehicle::Get(sel);

	if (v == wagon) return;

	if (wagon == nullptr) {
		if (head != nullptr) wagon = head->Last();
	} else {
		wagon = wagon->Previous();
		if (wagon == nullptr) return;
	}

	if (wagon == v) return;

	VehicleID target = (wagon == nullptr) ? VehicleID::Invalid() : wagon->index;
	MoveRailVehicleFlags move_flags = (IsCtrlPressed() ? MoveRailVehicleFlags::MoveChain : MoveRailVehicleFlags::None);
	Command<Commands::MoveVirtualRailVehicle>::Post(STR_ERROR_CAN_T_MOVE_VEHICLE, CommandCallback::VirtualTrainWagonsMoved, v->index, target, move_flags);
}

class TemplateCreateWindow : public Window {
private:
	Scrollbar *hscroll = nullptr;
	Scrollbar *vscroll = nullptr;
	Train *virtual_train = nullptr;
	bool *create_window_open = nullptr;            /// used to notify main window of progress (dummy way of disabling 'delete' while editing a template)
	VehicleID sel = VehicleID::Invalid();
	VehicleID vehicle_over = VehicleID::Invalid();
	bool sell_hovered{};                           ///< A vehicle is being dragged/hovered over the sell button.
	TemplateID template_index = INVALID_TEMPLATE;
	btree::btree_set<VehicleID> pending_deletions; ///< Vehicle IDs where deletion is in progress

public:
	TemplateCreateWindow(WindowDesc &desc, TemplateVehicle *to_edit, bool *window_open) : Window(desc)
	{
		this->invalidation_policy = WindowInvalidationPolicy::QueueSingle;
		this->CreateNestedTree();
		this->hscroll = this->GetScrollbar(TCW_SCROLLBAR_H_NEW_TMPL);
		this->vscroll = this->GetScrollbar(TCW_SCROLLBAR_V_NEW_TMPL);
		this->FinishInitNested(VehicleType::Train);
		/* a sprite */
		this->GetWidget<NWidgetCore>(TCW_SELL_TMPL)->SetSprite(SPR_SELL_TRAIN);

		this->owner = _local_company;

		this->create_window_open = window_open;
		this->template_index = (to_edit != nullptr) ? to_edit->index : INVALID_TEMPLATE;

		this->sel = VehicleID::Invalid();
		this->vehicle_over = VehicleID::Invalid();
		this->sell_hovered = false;

		if (to_edit != nullptr) {
			Command<Commands::VirtualTrainFromTemplate>::Post(STR_TMPL_CANT_CREATE, CommandCallback::SetVirtualTrain, to_edit->index, ClientID::Invalid);
		}

		this->resize.step_height = 1;

		UpdateButtonState();
	}

	void Close(int data = 0) override
	{
		if (this->virtual_train != nullptr) {
			Command<Commands::DeleteVirtualTrain>::Post(this->virtual_train->index);
			this->virtual_train = nullptr;
		}

		/* more cleanup */
		*this->create_window_open = false;
		CloseWindowById(WindowClass::BuildVirtualTrain, this->window_number);
		InvalidateWindowClassesData(WindowClass::TemplateReplacementGuiMain);
		this->Window::Close();
	}

	void SetVirtualTrain(Train *train)
	{
		if (this->virtual_train != nullptr) {
			Command<Commands::DeleteVirtualTrain>::Post(this->virtual_train->index);
		}

		this->virtual_train = train;
		if (this->virtual_train != nullptr) {
			assert(HasBit(this->virtual_train->subtype, GVSF_VIRTUAL));
		}
		UpdateButtonState();
	}

	virtual void OnResize() override
	{
		NWidgetCore *template_panel = this->GetWidget<NWidgetCore>(TCW_NEW_TMPL_PANEL);
		this->hscroll->SetCapacity(template_panel->current_x);

		NWidgetCore *info_panel = this->GetWidget<NWidgetCore>(TCW_INFO_PANEL);
		this->vscroll->SetCapacity(info_panel->current_y);
	}


	virtual void OnInvalidateData(int data = 0, bool gui_scope = true) override
	{
		if (this->template_index != INVALID_TEMPLATE) {
			if (TemplateVehicle::GetIfValid(this->template_index) == nullptr) {
				this->Close();
				return;
			}
		}

		if (!gui_scope) return;
		UpdateButtonState();
	}

	virtual void OnClick(Point pt, WidgetID widget, int click_count) override
	{
		switch(widget) {
			case TCW_NEW_TMPL_PANEL: {
				NWidgetBase *nwi = this->GetWidget<NWidgetBase>(TCW_NEW_TMPL_PANEL);
				ClickedOnVehiclePanel(pt.x - nwi->pos_x, pt.y - nwi->pos_y);
				break;
			}
			case TCW_NEW: {
				ShowTemplateTrainBuildVehicleWindow(&this->virtual_train);
				break;
			}
			case TCW_CLONE: {
				this->SetWidgetDirty(TCW_CLONE);
				this->ToggleWidgetLoweredState(TCW_CLONE);
				if (this->IsWidgetLowered(TCW_CLONE)) {
					SetObjectToPlaceWnd(SPR_CURSOR_CLONE_TRAIN, PAL_NONE, HT_VEHICLE, this);
				} else {
					ResetObjectToPlace();
				}
				break;
			}
			case TCW_OK: {
				if (this->virtual_train != nullptr) {
					Command<Commands::ReplaceTemplate>::Post(STR_ERROR_CAN_T_DO_THIS, this->template_index, this->virtual_train->index);
				} else if (this->template_index != INVALID_TEMPLATE) {
					Command<Commands::DeleteTemplateVehicle>::Post(this->template_index);
				}
				this->Close();
				break;
			}
			case TCW_CANCEL: {
				this->Close();
				break;
			}
			case TCW_REFIT: {
				if (this->virtual_train != nullptr) {
					ShowVehicleRefitWindow(this->virtual_train, INVALID_VEH_ORDER_ID, this, false, true);
				}
				break;
			}
		}
	}

	virtual bool OnVehicleSelect(const Vehicle *v) override
	{
		// throw away the current virtual train
		if (this->virtual_train != nullptr) {
			Command<Commands::DeleteVirtualTrain>::Post(this->virtual_train->index);
			this->virtual_train = nullptr;
		}

		// create a new one
		Command<Commands::VirtualTrainFromTrain>::Post(STR_TMPL_CANT_CREATE, CommandCallback::SetVirtualTrain, v->index, ClientID::Invalid);
		this->ToggleWidgetLoweredState(TCW_CLONE);
		ResetObjectToPlace();
		this->SetDirty();

		return true;
	}

	virtual void OnPlaceObjectAbort() override
	{
		this->sel = VehicleID::Invalid();
		this->vehicle_over = VehicleID::Invalid();
		this->RaiseButtons();
		this->SetDirty();
	}

	virtual void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case TCW_NEW_TMPL_PANEL: {
				if (this->virtual_train) {
					DrawTrainImage(this->virtual_train, r.Shrink(TRAIN_FRONT_SPACE, 2, 25, 0), this->sel, EngineImageType::InDepot, this->hscroll->GetPosition(), this->vehicle_over);
					DrawString(r.left, r.right, r.top, GetString(STR_JUST_DECIMAL, CeilDiv(this->virtual_train->gcache.cached_total_length * 10, TILE_SIZE), 1), TextColour::Black, AlignmentH::End, false, FontSize::Small);
				}
				break;
			}
			case TCW_INFO_PANEL: {
				if (this->virtual_train) {
					DrawPixelInfo tmp_dpi;

					if (!FillDrawPixelInfo(&tmp_dpi, r.left, r.top, r.right - r.left, r.bottom - r.top)) break;

					AutoRestoreBackup dpi_backup(_cur_dpi, &tmp_dpi);

					int y = ScaleGUITrad(4) - this->vscroll->GetPosition();
					int left = ScaleGUITrad(4);
					int right = (r.right - r.left) - ScaleGUITrad(4);
					bool buildable = true;
					Money buy_cost = 0;
					RailTypes types = static_cast<RailTypes>(UINT64_MAX);
					for (const Train *train = this->virtual_train; train != nullptr; train = train->GetNextUnit()) {
						const Engine *e = Engine::Get(train->engine_type);
						if (!IsEngineBuildable(train->engine_type, VehicleType::Train, train->owner)) {
							buildable = false;
						} else {
							types &= GetAllCompatibleRailTypes(e->VehInfo<RailVehicleInfo>().railtypes);
						}
						buy_cost += e->GetCost();
					}
					if (!buildable) {
						DrawString(left, right, y, STR_TMPL_WARNING_VEH_UNAVAILABLE);
						y += GetCharacterHeight(FontSize::Normal);
					} else if (types.None()) {
						DrawString(left, right, y, STR_TMPL_WARNING_VEH_NO_COMPATIBLE_RAIL_TYPE);
						y += GetCharacterHeight(FontSize::Normal);
					}

					DrawString(left, right, y, GetString(STR_TMPL_TEMPLATE_OVR_MULTIPLE,
							STR_TMPL_TEMPLATE_OVR_VALUE_LTBLUE,
							buy_cost,
							STR_TMPL_TEMPLATE_OVR_RUNNING_COST,
							this->virtual_train->GetDisplayRunningCost()));
					y += GetCharacterHeight(FontSize::Normal);

					/* Draw vehicle performance info */
					const bool original_acceleration = (_settings_game.vehicle.train_acceleration_model == AccelerationModel::Original ||
							GetAccelerationTypeRailTypes(VehicleAccelerationModel::Maglev).All(this->virtual_train->railtypes));
					const GroundVehicleCache *gcache = this->virtual_train->GetGroundVehicleCache();
					DrawString(left, right, y, GetString(original_acceleration ? STR_VEHICLE_INFO_WEIGHT_POWER_MAX_SPEED : STR_VEHICLE_INFO_WEIGHT_POWER_MAX_SPEED_MAX_TE,
							gcache->cached_weight,
							gcache->cached_power,
							this->virtual_train->GetDisplayMaxSpeed(),
							gcache->cached_max_te));
					y += GetCharacterHeight(FontSize::Normal);

					uint32_t full_cargo_weight = 0;
					for (const Train *train = this->virtual_train; train != nullptr; train = train->Next()) {
						full_cargo_weight += train->GetCargoWeight(train->cargo_cap);
					}
					if (full_cargo_weight > 0 || _settings_client.gui.show_train_weight_ratios_in_details) {
						uint full_weight = gcache->cached_weight + full_cargo_weight;
						if (_settings_client.gui.show_train_weight_ratios_in_details) {
							DrawString(left, right, y, GetString(STR_VEHICLE_INFO_FULL_WEIGHT_WITH_RATIOS,
									full_weight,
									STR_VEHICLE_INFO_WEIGHT_RATIOS,
									STR_VEHICLE_INFO_POWER_WEIGHT_RATIO,
									(100 * this->virtual_train->gcache.cached_power) / std::max<uint>(1, full_weight),
									GetAccelerationTypeRailTypes(VehicleAccelerationModel::Maglev).All(this->virtual_train->railtypes) ? STR_EMPTY : STR_VEHICLE_INFO_TE_WEIGHT_RATIO,
									(100 * this->virtual_train->gcache.cached_max_te) / std::max<uint>(1, full_weight)));
						} else {
							DrawString(left, right, y, GetString(STR_VEHICLE_INFO_FULL_WEIGHT_WITH_RATIOS,
									full_weight,
									STR_EMPTY,
									std::monostate{},
									std::monostate{},
									std::monostate{},
									std::monostate{}));
						}
						y += GetCharacterHeight(FontSize::Normal);
					}

					if (_settings_game.vehicle.train_acceleration_model != AccelerationModel::Original) {
						DrawString(left, right, y, GetString(STR_VEHICLE_INFO_MAX_SPEED_LOADED,
								GetTrainEstimatedMaxAchievableSpeed(this->virtual_train, gcache->cached_weight + full_cargo_weight, this->virtual_train->GetDisplayMaxSpeed())));
						y += GetCharacterHeight(FontSize::Normal);
					}

					/* Draw cargo summary */
					CargoArray cargo_caps{};
					for (const Train *tmp = this->virtual_train; tmp != nullptr; tmp = tmp->Next()) {
						cargo_caps[tmp->cargo_type] += tmp->cargo_cap;
					}
					y += GetCharacterHeight(FontSize::Normal);
					for (CargoType i{}; i < NUM_CARGO; ++i) {
						if (cargo_caps[i] > 0) {
							DrawString(left, right, y, GetString(STR_TMPL_CARGO_SUMMARY, i, cargo_caps[i]), TextColour::LightBlue, AlignmentH::Start);
							y += GetCharacterHeight(FontSize::Normal);
						}
					}
				}
				break;
			}
			default:
				break;
		}
	}

	virtual bool OnRightClick(Point pt, WidgetID widget) override
	{
		if (widget != TCW_NEW_TMPL_PANEL) return false;

		GetDepotVehiclePtData gdvp = { nullptr, nullptr };
		const Vehicle *v = nullptr;
		NWidgetBase *nwi = this->GetWidget<NWidgetBase>(TCW_NEW_TMPL_PANEL);
		DepotGUIAction mode = this->GetVehicleFromDepotWndPt(pt.x - nwi->pos_x, pt.y - nwi->pos_y, &v, &gdvp);
		v = gdvp.wagon;

		if (v == nullptr || mode != MODE_DRAG_VEHICLE) return false;

		CargoArray capacity{}, loaded{};

		/* Display info for single (articulated) vehicle, or for whole chain starting with selected vehicle */
		bool whole_chain = IsCtrlPressed();

		/* loop through vehicle chain and collect cargoes */
		uint num = 0;
		for (const Vehicle *w = v; w != nullptr; w = w->Next()) {
			if (w->cargo_cap > 0 && w->cargo_type < NUM_CARGO) {
				capacity[w->cargo_type] += w->cargo_cap;
				loaded  [w->cargo_type] += w->cargo.StoredCount();
			}

			if (w->type == VehicleType::Train && !w->HasArticulatedPart()) {
				num++;
				if (!whole_chain) break;
			}
		}

		/* Build tooltipstring */
		format_buffer details;

		for (CargoType cargo_type{}; cargo_type < NUM_CARGO; cargo_type++) {
			if (capacity[cargo_type] == 0) continue;

			AppendStringInPlace(details, STR_DEPOT_VEHICLE_TOOLTIP_CARGO,
					cargo_type,           // {CARGO} #1
					loaded[cargo_type],   // {CARGO} #2
					cargo_type,           // {SHORTCARGO} #1
					capacity[cargo_type]  // {SHORTCARGO} #2
			);
		}

		/* Show tooltip window */
		if (whole_chain) {
			GuiShowTooltips(this, GetEncodedString(STR_DEPOT_VEHICLE_TOOLTIP_CHAIN, num, details), TooltipCloseCondition::RightClick);
		} else {
			GuiShowTooltips(this, GetEncodedString(STR_DEPOT_VEHICLE_TOOLTIP, v->engine_type, details), TooltipCloseCondition::RightClick);
		}

		return true;
	}

	virtual void OnDragDrop(Point pt, WidgetID widget) override
	{
		switch (widget) {
			case TCW_NEW_TMPL_PANEL: {
				const Vehicle *v = nullptr;
				VehicleID sel = this->sel;

				this->sel = VehicleID::Invalid();
				this->SetDirty();

				NWidgetBase *nwi = this->GetWidget<NWidgetBase>(TCW_NEW_TMPL_PANEL);
				GetDepotVehiclePtData gdvp = { nullptr, nullptr };

				if (this->GetVehicleFromDepotWndPt(pt.x - nwi->pos_x, pt.y - nwi->pos_y, &v, &gdvp) == MODE_DRAG_VEHICLE && sel != VehicleID::Invalid()) {
					if (gdvp.wagon != nullptr && gdvp.wagon->index == sel && IsCtrlPressed()) {
						Command<Commands::ReverseTrainDirection>::Post(STR_ERROR_CAN_T_REVERSE_DIRECTION_RAIL_VEHICLE, CommandCallback::VirtualTrainWagonsMoved, Vehicle::Get(sel)->tile, Vehicle::Get(sel)->index, true);
					} else if (gdvp.wagon == nullptr || gdvp.wagon->index != sel) {
						this->vehicle_over = VehicleID::Invalid();
						TrainDepotMoveVehicle(gdvp.wagon, sel, gdvp.head);
					}
				}
				break;
			}
			case TCW_SELL_TMPL: {
				if (this->IsWidgetDisabled(widget)) return;
				if (this->sel == VehicleID::Invalid()) return;

				Train *train_to_delete = Train::Get(this->sel);

				this->pending_deletions.insert(this->sel);

				if (this->virtual_train == train_to_delete) {
					if (IsCtrlPressed()) {
						this->virtual_train = nullptr;
					} else {
						this->RearrangeVirtualTrain();
					}
				}

				SellVehicleFlags sell_flags = IsCtrlPressed() ? SellVehicleFlags::SellChain : SellVehicleFlags::None;
				Command<Commands::SellVirtualVehicle>::Post(STR_ERROR_CAN_T_SELL_TRAIN, CommandCallback::DeleteVirtualTrain, this->sel, sell_flags, ClientID::Invalid);

				this->sel = VehicleID::Invalid();

				this->SetDirty();
				UpdateButtonState();
				break;
			}
			default:
				this->sel = VehicleID::Invalid();
				this->SetDirty();
				break;
		}
		this->sell_hovered = false;
		_cursor.vehchain = false;
		this->sel = VehicleID::Invalid();
		this->SetDirty();
	}

	virtual void OnMouseDrag(Point pt, WidgetID widget) override
	{
		if (this->sel == VehicleID::Invalid()) return;

		bool is_sell_widget = widget == TCW_SELL_TMPL;
		if (is_sell_widget != this->sell_hovered) {
			this->sell_hovered = is_sell_widget;
			this->SetWidgetLoweredState(TCW_SELL_TMPL, is_sell_widget);
			this->SetWidgetDirty(TCW_SELL_TMPL);
		}

		/* A rail vehicle is dragged.. */
		if (widget != TCW_NEW_TMPL_PANEL) { // ..outside of the depot matrix.
			if (this->vehicle_over != VehicleID::Invalid()) {
				this->vehicle_over = VehicleID::Invalid();
				this->SetWidgetDirty(TCW_NEW_TMPL_PANEL);
			}
			return;
		}

		NWidgetBase *matrix = this->GetWidget<NWidgetBase>(widget);
		const Vehicle *v = nullptr;
		GetDepotVehiclePtData gdvp = {nullptr, nullptr};

		if (this->GetVehicleFromDepotWndPt(pt.x - matrix->pos_x, pt.y - matrix->pos_y, &v, &gdvp) != MODE_DRAG_VEHICLE) return;
		VehicleID new_vehicle_over = VehicleID::Invalid();
		if (gdvp.head != nullptr) {
			if (gdvp.wagon == nullptr && gdvp.head->Last()->index != this->sel) { // ..at the end of the train.
				/* NOTE: As a wagon can't be moved at the begin of a train, head index isn't used to mark a drag-and-drop
				 * destination inside a train. This head index is then used to indicate that a wagon is inserted at
				 * the end of the train.
				 */
				new_vehicle_over = gdvp.head->index;
			} else if (gdvp.wagon != nullptr && gdvp.head != gdvp.wagon &&
					gdvp.wagon->index != this->sel &&
					gdvp.wagon->Previous()->index != this->sel) { // ..over an existing wagon.
				new_vehicle_over = gdvp.wagon->index;
			}
		}
		if (this->vehicle_over == new_vehicle_over) return;

		this->vehicle_over = new_vehicle_over;
		this->SetWidgetDirty(widget);
	}

	virtual void OnPaint() override
	{
		uint min_width = 32;
		uint width = 0;
		uint height = ScaleGUITrad(8) + (3 * GetCharacterHeight(FontSize::Normal));
		CargoArray cargo_caps{};

		if (this->virtual_train != nullptr) {
			bool buildable = true;
			uint32_t full_cargo_weight = 0;
			for (Train *train = this->virtual_train; train != nullptr; train = train->GetNextUnit()) {
				width += train->GetDisplayImageWidth();
				cargo_caps[train->cargo_type] += train->cargo_cap;
				if (!IsEngineBuildable(train->engine_type, VehicleType::Train, train->owner)) buildable = false;
				full_cargo_weight += train->GetCargoWeight(train->cargo_cap);
			}
			if (!buildable) height += GetCharacterHeight(FontSize::Normal);
			if (full_cargo_weight > 0 || _settings_client.gui.show_train_weight_ratios_in_details) height += GetCharacterHeight(FontSize::Normal);
			if (_settings_game.vehicle.train_acceleration_model != AccelerationModel::Original) height += GetCharacterHeight(FontSize::Normal);

			for (CargoType i{}; i < NUM_CARGO; ++i) {
				if (cargo_caps[i] > 0) {
					height += GetCharacterHeight(FontSize::Normal);
				}
			}
		}

		min_width = std::max(min_width, width);
		this->hscroll->SetCount(min_width + 50);

		this->vscroll->SetCount(height);

		this->DrawWidgets();
	}

	struct GetDepotVehiclePtData {
		const Vehicle *head;
		const Vehicle *wagon;
	};

	enum DepotGUIAction {
		MODE_ERROR,
		MODE_DRAG_VEHICLE,
		MODE_SHOW_VEHICLE,
		MODE_START_STOP,
	};

	DepotGUIAction GetVehicleFromDepotWndPt(int x, int y, const Vehicle **veh, GetDepotVehiclePtData *d) const
	{
		const NWidgetCore *matrix_widget = this->GetWidget<NWidgetCore>(TCW_NEW_TMPL_PANEL);
		/* In case of RTL the widgets are swapped as a whole */
		if (_current_text_dir == TD_RTL) x = matrix_widget->current_x - x;

		x -= TRAIN_FRONT_SPACE;
		x += this->hscroll->GetPosition();

		const Train *v = this->virtual_train;
		d->head = d->wagon = v;

		/* find the vehicle in this row that was clicked */
		for (; v != nullptr; v = v->Next()) {
			x -= v->GetDisplayImageWidth();
			if (x < 0) break;
		}

		d->wagon = (v != nullptr ? v->GetFirstEnginePart() : nullptr);

		return MODE_DRAG_VEHICLE;
	}

	void ClickedOnVehiclePanel(int x, int y)
	{
		GetDepotVehiclePtData gdvp = { nullptr, nullptr };
		const Vehicle *v = nullptr;
		this->GetVehicleFromDepotWndPt(x, y, &v, &gdvp);

		v = gdvp.wagon;

		if (v != nullptr && VehicleClicked(v)) return;
		VehicleID sel = this->sel;

		if (sel != VehicleID::Invalid()) {
			this->sel = VehicleID::Invalid();
			TrainDepotMoveVehicle(v, sel, gdvp.head);
		} else if (v != nullptr) {
			SetObjectToPlaceWnd(SPR_CURSOR_MOUSE, PAL_NONE, HT_DRAG, this);
			SetMouseCursorVehicle(v, EngineImageType::InDepot);
			_cursor.vehchain = IsCtrlPressed();

			this->sel = v->index;
			this->SetDirty();
		}
	}

	EventState OnCTRLStateChange() override
	{
		if (this->sel != VehicleID::Invalid()) {
			_cursor.vehchain = IsCtrlPressed();
			this->SetWidgetDirty(TCW_NEW_TMPL_PANEL);
			return EventState::Handled;
		}

		return EventState::NotHandled;
	}

	void VirtualVehicleDeleted(VehicleID id)
	{
		this->pending_deletions.erase(id);
		this->RearrangeVirtualTrain();
	}

	void RearrangeVirtualTrain()
	{
		if (this->virtual_train == nullptr) return;
		this->virtual_train = this->virtual_train->First();
		assert(HasBit(this->virtual_train->subtype, GVSF_VIRTUAL));
		for (; this->virtual_train != nullptr; this->virtual_train = this->virtual_train->GetNextUnit()) {
			if (this->pending_deletions.count(this->virtual_train->index) == 0) break;
		}
	}

	void UpdateButtonState()
	{
		this->SetWidgetDisabledState(TCW_REFIT, this->virtual_train == nullptr);
	}

	bool IsNewGRFInspectable() const override
	{
		return true;
	}

	void ShowNewGRFInspectWindow() const override
	{
		if (this->virtual_train != nullptr) {
			::ShowNewGRFInspectWindow(GetGrfSpecFeature(VehicleType::Train), this->virtual_train->index.base());
		}
	}
};

void ShowTemplateCreateWindow(TemplateVehicle *to_edit, bool *create_window_open)
{
	if (BringWindowToFrontById(WindowClass::TemplateReplacementCreateTemplate, VehicleType::Train) != nullptr) return;
	new TemplateCreateWindow(_template_create_window_desc, to_edit, create_window_open);
}

void CcSetVirtualTrain(const CommandCost &result)
{
	if (result.Failed()) return;

	auto veh_id = result.GetResultData<VehicleID>();
	if (!veh_id.has_value()) return;

	Window *window = FindWindowById(WindowClass::TemplateReplacementCreateTemplate, 0);
	if (window != nullptr) {
		Train *train = Train::From(Vehicle::Get(*veh_id));
		((TemplateCreateWindow *)window)->SetVirtualTrain(train);
		window->InvalidateData();
	}
}

void CcVirtualTrainWagonsMoved(const CommandCost &result)
{
	if (result.Failed()) return;

	Window *window = FindWindowById(WindowClass::TemplateReplacementCreateTemplate, 0);
	if (window != nullptr) {
		((TemplateCreateWindow *)window)->RearrangeVirtualTrain();
		window->InvalidateData();
	}
}

void CcDeleteVirtualTrain(const CommandCost &result, VehicleID veh_id, SellVehicleFlags sell_flags, ClientID client)
{
	if (result.Failed()) return;

	Window *window = FindWindowById(WindowClass::TemplateReplacementCreateTemplate, 0);
	if (window != nullptr) {
		((TemplateCreateWindow *)window)->VirtualVehicleDeleted(veh_id);
		window->InvalidateData();
	}
}
