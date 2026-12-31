/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file group_gui.cpp GUI for the group window. */

#include "stdafx.h"
#include "textbuf_gui.h"
#include "command_func.h"
#include "error.h"
#include "vehicle_gui.h"
#include "vehicle_base.h"
#include "string_func.h"
#include "strings_func.h"
#include "window_func.h"
#include "vehicle_func.h"
#include "autoreplace_gui.h"
#include "company_func.h"
#include "dropdown_func.h"
#include "tilehighlight_func.h"
#include "vehicle_gui_base.h"
#include "core/geometry_func.hpp"
#include "company_base.h"
#include "company_gui.h"
#include "gui.h"
#include "gfx_func.h"
#include "tbtr_template_gui_main.h"
#include "newgrf_debug.h"
#include "group_cmd.h"
#include "group_gui.h"
#include "infrastructure_func.h"
#include "infrastructure_sale_cmd.h"
#include "infrastructure_sale_func.h"
#include "infrastructure_sale_gui.h"
#include "zoom_func.h"
#include "vehicle_cmd.h"
#include "fileio_type.h"
#include "fios.h"

#include "widgets/group_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

static constexpr std::initializer_list<NWidgetPart> _nested_group_widgets = {
	NWidget(NWID_HORIZONTAL), // Window header
		NWidget(WWT_CLOSEBOX, Colours::Grey),
		NWidget(WWT_CAPTION, Colours::Grey, WID_GL_CAPTION),
		NWidget(WWT_SHADEBOX, Colours::Grey),
		NWidget(WWT_DEFSIZEBOX, Colours::Grey),
		NWidget(WWT_STICKYBOX, Colours::Grey),
	EndContainer(),
	NWidget(NWID_HORIZONTAL),
		/* left part */
		NWidget(NWID_VERTICAL, NWidContainerFlag::BigFirst),
			NWidget(WWT_PANEL, Colours::Grey, WID_GL_ALL_VEHICLES), SetFill(1, 0), EndContainer(),
			NWidget(WWT_PANEL, Colours::Grey, WID_GL_DEFAULT_VEHICLES), SetFill(1, 0), EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_MATRIX, Colours::Grey, WID_GL_LIST_GROUP), SetMatrixDataTip(1, 0, STR_GROUPS_CLICK_ON_GROUP_FOR_TOOLTIP),
						SetFill(1, 0), SetResize(0, 1), SetScrollbar(WID_GL_LIST_GROUP_SCROLLBAR),
				NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_GL_LIST_GROUP_SCROLLBAR),
			EndContainer(),
			NWidget(WWT_PANEL, Colours::Grey, WID_GL_INFO), SetFill(1, 1), SetMinimalTextLines(3, WidgetDimensions::unscaled.framerect.Vertical()), EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_CREATE_GROUP),
						SetToolTip(STR_GROUP_CREATE_TOOLTIP),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_DELETE_GROUP),
						SetToolTip(STR_GROUP_DELETE_TOOLTIP),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_RENAME_GROUP),
						SetToolTip(STR_GROUP_RENAME_TOOLTIP),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_LIVERY_GROUP),
						SetToolTip(STR_GROUP_LIVERY_TOOLTIP),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GL_COLLAPSE_ALL_GROUPS),
						SetStringTip(STR_GROUP_COLLAPSE_ALL, STR_GROUP_COLLAPSE_ALL),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GL_EXPAND_ALL_GROUPS),
						SetStringTip(STR_GROUP_EXPAND_ALL, STR_GROUP_EXPAND_ALL),
				NWidget(WWT_PANEL, Colours::Grey), SetFill(1, 0), EndContainer(),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_REPLACE_PROTECTION),
						SetToolTip(STR_GROUP_REPLACE_PROTECTION_TOOLTIP),
			EndContainer(),
		EndContainer(),
		/* right part */
		NWidget(NWID_VERTICAL),
			NWidget(NWID_HORIZONTAL),
				NWidget(NWID_VERTICAL, NWidContainerFlag::EqualSize),
					NWidget(WWT_TEXTBTN, Colours::Grey, WID_GL_GROUP_BY_ORDER), SetFill(1, 1), SetMinimalSize(0, 12), SetStringTip(STR_STATION_VIEW_GROUP, STR_TOOLTIP_GROUP_ORDER),
					NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GL_SORT_BY_ORDER), SetFill(1, 1), SetMinimalSize(0, 12), SetStringTip(STR_BUTTON_SORT_BY, STR_TOOLTIP_SORT_ORDER),
				EndContainer(),
				NWidget(NWID_VERTICAL, NWidContainerFlag::EqualSize),
					NWidget(WWT_DROPDOWN, Colours::Grey, WID_GL_GROUP_BY_DROPDOWN), SetFill(1, 1), SetMinimalSize(0, 12), SetToolTip(STR_TOOLTIP_GROUP_ORDER),
					NWidget(WWT_DROPDOWN, Colours::Grey, WID_GL_SORT_BY_DROPDOWN), SetFill(1, 1), SetMinimalSize(0, 12), SetToolTip(STR_TOOLTIP_SORT_CRITERIA),
				EndContainer(),
				NWidget(NWID_VERTICAL, NWidContainerFlag::EqualSize),
					NWidget(WWT_PANEL, Colours::Grey), SetMinimalTextLines(1, WidgetDimensions::unscaled.framerect.Vertical()), SetFill(0, 1), SetResize(1, 0), EndContainer(),
					NWidget(NWID_HORIZONTAL),
						NWidget(WWT_DROPDOWN, Colours::Grey, WID_GL_FILTER_BY_CARGO), SetMinimalSize(0, 12), SetFill(0, 1), SetToolTip(STR_TOOLTIP_FILTER_CRITERIA),
						NWidget(WWT_PANEL, Colours::Grey), SetMinimalSize(0, 12), SetFill(0, 1), SetResize(1, 0), EndContainer(),
					EndContainer(),
				EndContainer(),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_MATRIX, Colours::Grey, WID_GL_LIST_VEHICLE), SetMinimalSize(248, 0), SetMatrixDataTip(1, 0), SetResize(1, 1), SetFill(1, 0), SetScrollbar(WID_GL_LIST_VEHICLE_SCROLLBAR),
				NWidget(NWID_VSCROLLBAR, Colours::Grey, WID_GL_LIST_VEHICLE_SCROLLBAR),
			EndContainer(),
			NWidget(WWT_PANEL, Colours::Grey), SetMinimalSize(1, 0), SetFill(1, 1), SetResize(1, 0), EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_GL_AVAILABLE_VEHICLES), SetMinimalSize(106, 12),
						SetToolTip(STR_VEHICLE_LIST_AVAILABLE_ENGINES_TOOLTIP),
				NWidget(WWT_PANEL, Colours::Grey), SetMinimalSize(0, 12), SetFill(1, 0), SetResize(1, 0), EndContainer(),
				NWidget(WWT_DROPDOWN, Colours::Grey, WID_GL_MANAGE_VEHICLES_DROPDOWN), SetMinimalSize(118, 12),
						SetStringTip(STR_VEHICLE_LIST_MANAGE_LIST, STR_VEHICLE_LIST_MANAGE_LIST_TOOLTIP),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_STOP_ALL), SetAspect(WidgetDimensions::ASPECT_VEHICLE_FLAG),
						SetSpriteTip(SPR_FLAG_VEH_STOPPED, STR_VEHICLE_LIST_MASS_STOP_LIST_TOOLTIP),
				NWidget(WWT_PUSHIMGBTN, Colours::Grey, WID_GL_START_ALL), SetAspect(WidgetDimensions::ASPECT_VEHICLE_FLAG),
						SetSpriteTip(SPR_FLAG_VEH_RUNNING, STR_VEHICLE_LIST_MASS_START_LIST_TOOLTIP),
				NWidget(WWT_RESIZEBOX, Colours::Grey),
			EndContainer(),
		EndContainer(),
	EndContainer(),
};

/**
 * Add children to GUI group list to build a hierarchical tree.
 * @param dst Destination list.
 * @param src Source list.
 * @param fold Whether to handle group folding/hiding.
 * @param parent Current tree parent (set by self with recursion).
 * @param indent Current tree indentation level (set by self with recursion).
 */
static void GuiGroupListAddChildren(GUIGroupList &dst, const GUIGroupList &src, GroupFoldBits fold, GroupID parent = GroupID::Invalid(), uint8_t indent = 0)
{
	for (const auto &item : src) {
		if (item.group->parent != parent) continue;

		dst.emplace_back(item.group, indent);

		if (fold != GroupFoldBits::None && item.group->IsFolded(fold)) {
			/* Test if this group has children at all. If not, the folded flag should be cleared to avoid lingering unfold buttons in the list. */
			GroupID groupid = item.group->index;
			bool has_children = std::any_of(src.begin(), src.end(), [groupid](const auto &child) { return child.group->parent == groupid; });
			SetFlagState(const_cast<Group *>(item.group)->folded_mask, fold, has_children);
		} else {
			GuiGroupListAddChildren(dst, src, fold, item.group->index, indent + 1);
		}
	}

	if (indent > 0 || dst.empty()) return;

	/* Hierarchy is complete, traverse in reverse to find where indentation levels continue. */
	uint16_t level_mask = 0;
	for (auto it = std::rbegin(dst); std::next(it) != std::rend(dst); ++it) {
		auto next_it = std::next(it);
		AssignBit(level_mask, it->indent, it->indent <= next_it->indent);
		next_it->level_mask = level_mask;
	}
}

/**
 * Build GUI group list, a sorted hierarchical list of groups for owner and vehicle type.
 * @param list Destination list, owned by the caller.
 * @param fold Whether to handle group folding/hiding.
 * @param owner Owner of groups.
 * @param veh_type Vehicle type of groups.
 */
void BuildGuiGroupList(GUIGroupList &dst, GroupFoldBits fold, Owner owner, VehicleType veh_type)
{
	GUIGroupList list;

	for (const Group *g : Group::Iterate()) {
		if (g->owner == owner && g->vehicle_type == veh_type) {
			list.emplace_back(g, 0);
		}
	}

	list.ForceResort();

	/* Sort the groups by their name */
	std::array<std::pair<const Group *, format_buffer_sized<128>>, 2> last_group{};

	list.Sort([&last_group](const GUIGroupListItem &a, const GUIGroupListItem &b) -> bool {
		auto process_group = [&](size_t index, const Group *group) -> std::string_view {
			if (!group->name.empty()) {
				return group->name;
			}
			if (group != last_group[index].first) {
				last_group[index].first = group;
				last_group[index].second.clear();
				AppendStringInPlace(last_group[index].second, STR_GROUP_NAME, group->index);
			}
			return last_group[index].second;
		};

		int r = StrNaturalCompare(process_group(0, a.group), process_group(1, b.group)); // Sort by name (natural sorting).
		if (r == 0) return a.group->number < b.group->number;
		return r < 0;
	});

	GuiGroupListAddChildren(dst, list, fold, GroupID::Invalid(), 0);
}

/** Columns in the group list. */
enum VehicleGroupColumns : uint8_t {
	VGC_FOLD,          ///< Fold / Unfold button.
	VGC_NAME,          ///< Group name.
	VGC_PROTECT,       ///< Autoreplace protect icon.
	VGC_AUTOREPLACE,   ///< Autoreplace active icon.
	VGC_PROFIT,        ///< Profit icon.
	VGC_NUMBER,        ///< Number of vehicles in the group.

	VGC_END
};
DECLARE_INCREMENT_DECREMENT_OPERATORS(VehicleGroupColumns);

class VehicleGroupWindow : public BaseVehicleListWindow {
private:
	GroupID group_sel = GroupID::Invalid(); ///< Selected group (for drag/drop)
	GroupID group_rename = GroupID::Invalid(); ///< Group being renamed, GroupID::Invalid() if none
	GroupID group_over = GroupID::Invalid(); ///< Group over which a vehicle is dragged, GroupID::Invalid() if none
	GroupID group_confirm = GroupID::Invalid(); ///< Group awaiting delete confirmation
	GroupID group_auction = GroupID::Invalid(); ///< Group for which an auction is being configured
	AuctionTermsDialog auction_dialog{}; ///< Dialogs for the reserve price and the duration of an auction
	GUIGroupList groups{}; ///< List of groups
	uint tiny_step_height = 0; ///< Step height for the group list
	Scrollbar *group_sb = nullptr;

	std::array<Dimension, VGC_END> column_size{}; ///< Size of the columns in the group list.
	std::array<Rect, VGC_END> column_rects{};
	bool last_overlay_state = false;

	Money money_this_year;
	Money money_last_year;
	uint32_t occupancy_ratio;

	/**
	 * (Re)Build the group list.
	 *
	 * @param owner The owner of the window
	 */
	void BuildGroupList(Owner owner)
	{
		if (!this->groups.NeedRebuild()) return;

		this->groups.clear();

		bool enable_expand_all = false;
		bool enable_collapse_all = false;

		for (const Group *g : Group::Iterate()) {
			if (g->owner == owner && g->vehicle_type == this->vli.vtype && g->parent != GroupID::Invalid()) {
				if (Group::Get(g->parent)->IsFolded(GroupFoldBits::GroupView)) {
					enable_expand_all = true;
				} else {
					enable_collapse_all = true;
				}
			}
		}

		this->SetWidgetDisabledState(WID_GL_EXPAND_ALL_GROUPS, !enable_expand_all);
		this->SetWidgetDisabledState(WID_GL_COLLAPSE_ALL_GROUPS, !enable_collapse_all);

		BuildGuiGroupList(this->groups, GroupFoldBits::GroupView, owner, this->vli.vtype);

		this->groups.RebuildDone();

		/* Change selection if group is currently hidden by fold */
		const Group *g = Group::GetIfValid(this->vli.index);
		while (g != nullptr) {
			g = Group::GetIfValid(g->parent);
			if (g != nullptr && g->IsFolded(GroupFoldBits::GroupView)) {
				this->vli.SetIndex(g->index);
				this->vehgroups.ForceRebuild();
			}
		}
	}

	/**
	 * Compute tiny_step_height and column_size
	 * @return Total width required for the group list.
	 */
	uint ComputeGroupInfoSize()
	{
		this->column_size[VGC_FOLD] = maxdim(GetScaledSpriteSize(SPR_CIRCLE_FOLDED), GetScaledSpriteSize(SPR_CIRCLE_UNFOLDED));
		this->tiny_step_height = this->column_size[VGC_FOLD].height;

		this->column_size[VGC_NAME] = maxdim(GetStringBoundingBox(STR_GROUP_DEFAULT_TRAINS + to_underlying(this->vli.vtype)), GetStringBoundingBox(STR_GROUP_ALL_TRAINS + to_underlying(this->vli.vtype)));
		this->column_size[VGC_NAME].width = std::max((170u * GetCharacterHeight(FontSize::Normal)) / 10u, this->column_size[VGC_NAME].width) + WidgetDimensions::scaled.hsep_indent;
		this->tiny_step_height = std::max(this->tiny_step_height, this->column_size[VGC_NAME].height);

		this->column_size[VGC_PROTECT] = GetScaledSpriteSize(SPR_GROUP_REPLACE_PROTECT);
		this->tiny_step_height = std::max(this->tiny_step_height, this->column_size[VGC_PROTECT].height);

		this->column_size[VGC_AUTOREPLACE] = GetScaledSpriteSize(SPR_GROUP_REPLACE_ACTIVE);
		this->tiny_step_height = std::max(this->tiny_step_height, this->column_size[VGC_AUTOREPLACE].height);

		this->column_size[VGC_PROFIT].width = 0;
		this->column_size[VGC_PROFIT].height = 0;
		static const SpriteID profit_sprites[] = {SPR_PROFIT_NA, SPR_PROFIT_NEGATIVE, SPR_PROFIT_SOME, SPR_PROFIT_LOT};
		for (const auto &profit_sprite : profit_sprites) {
			Dimension d = GetScaledSpriteSize(profit_sprite);
			this->column_size[VGC_PROFIT] = maxdim(this->column_size[VGC_PROFIT], d);
		}
		this->tiny_step_height = std::max(this->tiny_step_height, this->column_size[VGC_PROFIT].height);

		int num_vehicle = GetGroupNumVehicle(this->vli.company, ALL_GROUP, this->vli.vtype);
		uint64_t max_value = GetParamMaxValue(num_vehicle, 3, FontSize::Small);
		this->column_size[VGC_NUMBER] = GetStringBoundingBox(GetString(STR_GROUP_COUNT_WITH_SUBGROUP, max_value, max_value));
		this->tiny_step_height = std::max(this->tiny_step_height, this->column_size[VGC_NUMBER].height);

		this->tiny_step_height += WidgetDimensions::scaled.framerect.Vertical() + ScaleGUITrad(2);

		return WidgetDimensions::scaled.framerect.left +
			this->column_size[VGC_FOLD].width + WidgetDimensions::scaled.hsep_normal +
			this->column_size[VGC_NAME].width + WidgetDimensions::scaled.hsep_wide +
			this->column_size[VGC_PROTECT].width + WidgetDimensions::scaled.hsep_normal +
			this->column_size[VGC_AUTOREPLACE].width + WidgetDimensions::scaled.hsep_normal +
			this->column_size[VGC_PROFIT].width + WidgetDimensions::scaled.hsep_normal +
			this->column_size[VGC_NUMBER].width +
			WidgetDimensions::scaled.framerect.right;
	}

	/**
	 * Update precalculated column rects for drawing group information.
	 */
	void UpdateColumnRects()
	{
		bool rtl = _current_text_dir == TD_RTL;
		Rect r = this->GetWidget<NWidgetCore>(WID_GL_LIST_GROUP)->GetCurrentRect().Shrink(WidgetDimensions::scaled.framerect);

		/* Place columns before VGC_NAME from start to end. */
		for (VehicleGroupColumns lc{}; lc != VGC_NAME; ++lc) {
			this->column_rects[lc] = r.WithWidth(this->column_size[lc].width, rtl);
			r = r.Indent(this->column_size[lc].width + WidgetDimensions::scaled.hsep_normal, rtl);
		}
		/* Place columns after VGC_NAME from end to start. */
		for (VehicleGroupColumns lc{VGC_END - 1}; lc != VGC_NAME; --lc) {
			this->column_rects[lc] = r.WithWidth(this->column_size[lc].width, !rtl);
			r = r.Indent(this->column_size[lc].width + WidgetDimensions::scaled.hsep_normal, !rtl);
		}
		/* Name column fills remaining space. */
		this->column_rects[VGC_NAME] = r;
	}

	/**
	 * Get the string to draw for the given group.
	 * @param g_id Group to get string for.
	 * @return Formatted string to draw.
	 */
	std::string GetGroupNameString(GroupID g_id) const
	{
		if (IsAllGroupID(g_id)) return GetString(STR_GROUP_ALL_TRAINS + to_underlying(this->vli.vtype));
		if (IsDefaultGroupID(g_id)) return GetString(STR_GROUP_DEFAULT_TRAINS + to_underlying(this->vli.vtype));
		return GetString(STR_GROUP_NAME, g_id);
	}

	/**
	 * Get the profit sprite ID to draw for the given group.
	 * @param g_id Group to get profit sprite ID for.
	 * @return SpriteID to draw.
	 */
	SpriteID GetGroupProfitSpriteID(GroupID g_id) const
	{
		uint num_vehicle_min_age = GetGroupNumVehicleMinAge(this->vli.company, g_id, this->vli.vtype);
		if (num_vehicle_min_age == 0) return SPR_PROFIT_NA;

		Money profit_last_year_min_age = GetGroupProfitLastYearMinAge(this->vli.company, g_id, this->vli.vtype);
		if (profit_last_year_min_age < 0) return SPR_PROFIT_NEGATIVE;
		if (profit_last_year_min_age < VEHICLE_PROFIT_THRESHOLD * num_vehicle_min_age) return SPR_PROFIT_SOME;
		return SPR_PROFIT_LOT;
	}

	/**
	 * Draw a row in the group list.
	 * @param r Rect to draw row in.
	 * @param g_id Group to list.
	 * @param level_mask Bitset with the vertical lines of the tree that need to be drawn before this group.
	 * @param indent Indentation level.
	 * @param protection Whether autoreplace protection is set.
	 * @param has_children Whether the group has children and should have a fold / unfold button.
	 */
	void DrawGroupInfo(Rect r, GroupID g_id, uint16_t level_mask = 0, uint8_t indent = 0, bool protection = false, bool has_children = false) const
	{
		/* Highlight the group if a vehicle is dragged over it */
		if (g_id == this->group_over) {
			GfxFillRect(r.Shrink(WidgetDimensions::scaled.bevel), GetColourGradient(Colours::Grey, Shade::Lightest));
		}

		if (g_id == NEW_GROUP) return;

		/* draw the selected group in white, else we draw it in black */
		TextColour colour = g_id == this->vli.ToGroupID() ? TextColour::White : TextColour::Black;
		const GroupStatistics &stats = GroupStatistics::Get(this->vli.company, g_id, this->vli.vtype);
		bool rtl = _current_text_dir == TD_RTL;

		const int offset = (rtl ? -(int)this->column_size[VGC_FOLD].width : (int)this->column_size[VGC_FOLD].width) / 2;
		const int level_width = rtl ? -WidgetDimensions::scaled.hsep_indent : WidgetDimensions::scaled.hsep_indent;
		const PixelColour linecolour = GetColourGradient(Colours::Orange, Shade::Normal);

		r = r.Shrink(WidgetDimensions::scaled.framerect, RectPadding::zero);
		if (indent > 0) {
			/* Draw tree continuation lines. */
			int tx = (rtl ? r.right : r.left) + offset;
			for (uint lvl = 1; lvl <= indent; ++lvl) {
				if (HasBit(level_mask, lvl)) GfxDrawLine(tx, r.top, tx, r.bottom, linecolour, WidgetDimensions::scaled.fullbevel.top);
				if (lvl < indent) tx += level_width;
			}
			/* Draw our node in the tree. */
			int ycentre = CentreBounds(r.top, r.bottom, WidgetDimensions::scaled.fullbevel.top);
			if (!HasBit(level_mask, indent)) GfxDrawLine(tx, r.top, tx, ycentre, linecolour, WidgetDimensions::scaled.fullbevel.top);
			GfxDrawLine(tx, ycentre, tx + offset - (rtl ? -1 : 1), ycentre, linecolour, WidgetDimensions::scaled.fullbevel.top);
		}

		/* draw fold / unfold button */
		if (has_children) {
			DrawSpriteIgnorePadding(Group::Get(g_id)->IsFolded(GroupFoldBits::GroupView) ? SPR_CIRCLE_FOLDED : SPR_CIRCLE_UNFOLDED, PAL_NONE, r.WithX(this->column_rects[VGC_FOLD]).Translate(indent * level_width, 0), {AlignmentH::Centre, AlignmentV::Middle});
		}

		/* draw group name */
		DrawString(r.WithX(this->column_rects[VGC_NAME]).Indent(indent * WidgetDimensions::scaled.hsep_indent, rtl).CentreToHeight(this->column_size[VGC_NAME].height), this->GetGroupNameString(g_id), colour);

		/* draw autoreplace protection */
		if (protection) {
			DrawSpriteIgnorePadding(SPR_GROUP_REPLACE_PROTECT, PAL_NONE, r.WithX(this->column_rects[VGC_PROTECT]), {AlignmentH::Centre, AlignmentV::Middle});
		}

		/* draw autoreplace status */
		if (stats.autoreplace_defined) {
			DrawSpriteIgnorePadding(SPR_GROUP_REPLACE_ACTIVE, stats.autoreplace_finished ? PALETTE_CRASH : PAL_NONE, r.WithX(this->column_rects[VGC_AUTOREPLACE]), {AlignmentH::Centre, AlignmentV::Middle});
		}

		/* draw the profit icon */
		DrawSpriteIgnorePadding(this->GetGroupProfitSpriteID(g_id), PAL_NONE, r.WithX(this->column_rects[VGC_PROFIT]), {AlignmentH::Centre, AlignmentV::Middle});

		/* draw the number of vehicles of the group */
		int num_vehicle_with_subgroups = GetGroupNumVehicle(this->vli.company, g_id, this->vli.vtype);
		int num_vehicle = GroupStatistics::Get(this->vli.company, g_id, this->vli.vtype).num_vehicle;
		if (IsAllGroupID(g_id) || IsDefaultGroupID(g_id) || num_vehicle_with_subgroups == num_vehicle) {
			DrawString(r.WithX(this->column_rects[VGC_NUMBER]).CentreToHeight(this->column_size[VGC_NUMBER].height), GetString(STR_JUST_COMMA, num_vehicle), colour, AlignmentH::ForceRight, false, FontSize::Small);
		} else {
			DrawString(r.WithX(this->column_rects[VGC_NUMBER]).CentreToHeight(this->column_size[VGC_NUMBER].height), GetString(STR_GROUP_COUNT_WITH_SUBGROUP, num_vehicle, num_vehicle_with_subgroups - num_vehicle), colour, AlignmentH::ForceRight);
		}
	}

	/**
	 * Mark the widget containing the currently highlighted group as dirty.
	 */
	void DirtyHighlightedGroupWidget()
	{
		if (this->group_over == GroupID::Invalid()) return;

		if (IsAllGroupID(this->group_over)) {
			this->SetWidgetDirty(WID_GL_ALL_VEHICLES);
		} else if (IsDefaultGroupID(this->group_over)) {
			this->SetWidgetDirty(WID_GL_DEFAULT_VEHICLES);
		} else {
			this->SetWidgetDirty(WID_GL_LIST_GROUP);
		}
	}

	void SetAllGroupsFoldState(bool folded)
	{
		for (const Group *g : Group::Iterate()) {
			if (g->owner == this->owner && g->vehicle_type == this->vli.vtype) {
				if (g->parent != GroupID::Invalid()) {
					SetFlagState(Group::Get(g->parent)->folded_mask, GroupFoldBits::GroupView, folded);
				}
			}
		}
		this->groups.ForceRebuild();
		this->SetDirty();
	}

	bool RecalculateInfoTotals()
	{
		Money this_year = 0;
		Money last_year = 0;
		uint32_t occupancy = 0;
		uint vehicle_count = (uint)this->vehicles.size();

		for (uint i = 0; i < vehicle_count; i++) {
			const Vehicle *v = this->vehicles[i];
			assert(v->owner == this->vli.company);

			this_year += v->GetDisplayProfitThisYear();
			last_year += v->GetDisplayProfitLastYear();
			occupancy += v->trip_occupancy;
		}

		uint32_t occupancy_ratio = vehicle_count ? occupancy / vehicle_count : 0;

		bool ret = (this->money_this_year != this_year) || (this->money_last_year != last_year) || (occupancy_ratio != this->occupancy_ratio);
		this->money_this_year = this_year;
		this->money_last_year = last_year;
		this->occupancy_ratio = occupancy_ratio;
		return ret;
	}

	void UpdateVehicleLists()
	{
		bool recalculate_totals = this->vehgroups.NeedRebuild();
		this->BuildVehicleList();
		this->SortVehicleList();
		if (recalculate_totals) this->RecalculateInfoTotals();
	}

public:
	VehicleGroupWindow(WindowDesc &desc, WindowNumber window_number, const VehicleListIdentifier &vli) : BaseVehicleListWindow(desc, vli)
	{
		this->invalidation_policy = WindowInvalidationPolicy::NoQueue;

		this->CreateNestedTree();

		this->vscroll = this->GetScrollbar(WID_GL_LIST_VEHICLE_SCROLLBAR);
		this->group_sb = this->GetScrollbar(WID_GL_LIST_GROUP_SCROLLBAR);

		this->vli.SetIndex(ALL_GROUP);

		this->groups.ForceRebuild();
		this->groups.NeedResort();
		this->BuildGroupList(vli.company);
		this->group_sb->SetCount(this->groups.size());

		this->GetWidget<NWidgetCore>(WID_GL_CAPTION)->SetString(STR_VEHICLE_LIST_TRAIN_CAPTION + to_underlying(this->vli.vtype));
		this->GetWidget<NWidgetCore>(WID_GL_LIST_VEHICLE)->SetToolTip(STR_VEHICLE_LIST_TRAIN_LIST_TOOLTIP + to_underlying(this->vli.vtype));

		this->GetWidget<NWidgetCore>(WID_GL_CREATE_GROUP)->SetSprite(SPR_GROUP_CREATE_TRAIN + to_underlying(this->vli.vtype));
		this->GetWidget<NWidgetCore>(WID_GL_RENAME_GROUP)->SetSprite(SPR_GROUP_RENAME_TRAIN + to_underlying(this->vli.vtype));
		this->GetWidget<NWidgetCore>(WID_GL_DELETE_GROUP)->SetSprite(SPR_GROUP_DELETE_TRAIN + to_underlying(this->vli.vtype));
		this->GetWidget<NWidgetCore>(WID_GL_LIVERY_GROUP)->SetSprite(SPR_GROUP_LIVERY_TRAIN + to_underlying(this->vli.vtype));
		this->GetWidget<NWidgetCore>(WID_GL_REPLACE_PROTECTION)->SetSprite(SPR_GROUP_REPLACE_OFF_TRAIN + to_underlying(this->vli.vtype));

		this->FinishInitNested(window_number);
		this->owner = vli.company;

		this->BuildVehicleList();
		this->SortVehicleList();
		this->RecalculateInfoTotals();
	}

	void Close(int data = 0) override
	{
		*this->sorting = this->vehgroups.GetListing();
		this->Window::Close();
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		switch (widget) {
			case WID_GL_LIST_GROUP:
				size.width = this->ComputeGroupInfoSize();
				fill.height = resize.height = this->tiny_step_height;
				break;

			case WID_GL_ALL_VEHICLES:
			case WID_GL_DEFAULT_VEHICLES:
				size.width = this->ComputeGroupInfoSize();
				size.height = this->tiny_step_height;
				break;

			case WID_GL_INFO: {
				uint left_side = 0;
				for (const StringID &label : {STR_GROUP_PROFIT_THIS_PERIOD, STR_GROUP_PROFIT_THIS_YEAR, STR_GROUP_PROFIT_LAST_PERIOD, STR_GROUP_PROFIT_LAST_YEAR, STR_GROUP_OCCUPANCY}) {
					left_side = std::max(left_side, GetStringBoundingBox(label).width);
				}

				/* Guestimate that 12 digits is reasonable*/
				uint right_side = std::max(
					GetStringBoundingBox(GetString(STR_GROUP_OCCUPANCY_VALUE, GetParamMaxDigits(3))).width,
					GetStringBoundingBox(GetString(STR_JUST_CURRENCY_LONG, GetParamMaxDigits(12))).width
				);

				size.width = left_side + WidgetDimensions::scaled.hsep_wide + right_side + padding.width;
				break;
			}

			case WID_GL_SORT_BY_ORDER: {
				Dimension d = GetStringBoundingBox(this->GetWidget<NWidgetCore>(widget)->GetString());
				d.width += padding.width + Window::SortButtonWidth() * 2; // Doubled since the string is centred and it also looks better.
				d.height += padding.height;
				size = maxdim(size, d);
				break;
			}

			case WID_GL_LIST_VEHICLE:
				this->ComputeGroupInfoSize();
				fill.height = resize.height = GetVehicleListHeight(this->vli.vtype, this->tiny_step_height);
				size.height = 4 * resize.height;
				break;

			case WID_GL_GROUP_BY_DROPDOWN:
				size.width = GetStringListWidth(this->vehicle_group_by_names) + padding.width;
				break;

			case WID_GL_SORT_BY_DROPDOWN:
				size.width = GetStringListWidth(EconTime::UsingWallclockUnits() ? this->vehicle_group_none_sorter_names_wallclock : this->vehicle_group_none_sorter_names_calendar);
				size.width = std::max(size.width, GetStringListWidth(EconTime::UsingWallclockUnits() ? this->vehicle_group_shared_orders_sorter_names_wallclock : this->vehicle_group_shared_orders_sorter_names_calendar));
				size.width += padding.width;
				break;

			case WID_GL_FILTER_BY_CARGO:
				size.width = std::max(size.width, GetDropDownListDimension(this->BuildCargoDropDownList(true)).width + padding.width);
				break;

			case WID_GL_MANAGE_VEHICLES_DROPDOWN: {
				Dimension d = this->GetActionDropdownSize(true, true, this->vli.vtype == VehicleType::Train);
				d.height += padding.height;
				d.width  += padding.width;
				size = maxdim(size, d);
				break;
			}
		}
	}

	/**
	 * Some data on this window has become invalid.
	 * @param data Information about the changed data.
	 * @param gui_scope Whether the call is done from GUI scope. You may not do everything when not in GUI scope. See #InvalidateWindowData() for details.
	 */
	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (data == 0) {
			/* This needs to be done in command-scope to enforce rebuilding before resorting invalid data */
			this->vehgroups.ForceRebuild();
			this->groups.ForceRebuild();
		} else {
			this->vehgroups.ForceResort();
			this->groups.ForceResort();
		}

		/* Process ID-invalidation in command-scope as well */
		if (this->group_rename != GroupID::Invalid() && !Group::IsValidID(this->group_rename)) {
			CloseWindowByClass(WindowClass::QueryString);
			this->group_rename = GroupID::Invalid();
		}

		GroupID group = this->vli.ToGroupID();
		/* The group may also have been sold to another company. */
		if (!(IsAllGroupID(group) || IsDefaultGroupID(group) || (Group::IsValidID(group) && Group::Get(group)->owner == this->vli.company))) {
			this->vli.SetIndex(ALL_GROUP);
			HideDropDownMenu(this);
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		switch (widget) {

			case WID_GL_FILTER_BY_CARGO:
				return GetString(this->GetCargoFilterLabel(this->cargo_filter_criteria));

			case WID_GL_AVAILABLE_VEHICLES:
				return GetString(STR_VEHICLE_LIST_AVAILABLE_TRAINS + to_underlying(this->vli.vtype));

			case WID_GL_CAPTION:
				/* If selected_group == DEFAULT_GROUP || ALL_GROUP, draw the standard caption
				 * We list all vehicles or ungrouped vehicles */
				if (IsDefaultGroupID(this->vli.ToGroupID()) || IsAllGroupID(this->vli.ToGroupID())) {
					return GetString(stringid, STR_COMPANY_NAME, this->vli.company, this->vehicles.size(), this->vehicles.size());
				} else {
					uint num_vehicle = GetGroupNumVehicle(this->vli.company, this->vli.ToGroupID(), this->vli.vtype);

					return GetString(stringid, STR_GROUP_NAME, this->vli.ToGroupID(), num_vehicle, num_vehicle);
				}

			default:
				return this->Window::GetWidgetString(widget, stringid);
		}
	}

	void OnPaint() override
	{
		this->BuildGroupList(this->owner);

		/* If we select the all vehicles, this->list will contain all vehicles of the owner
		 * else this->list will contain all vehicles which belong to the selected group */
		this->UpdateVehicleLists();

		this->group_sb->SetCount(this->groups.size());
		this->vscroll->SetCount(this->vehgroups.size());

		/* The drop down menu is out, *but* it may not be used, retract it. */
		if (!this->ShouldShowActionDropdownList() && this->IsWidgetLowered(WID_GL_MANAGE_VEHICLES_DROPDOWN)) {
			this->RaiseWidget(WID_GL_MANAGE_VEHICLES_DROPDOWN);
			HideDropDownMenu(this);
		}

		/* Disable all lists management button when the list is empty */
		this->SetWidgetDisabledState(WID_GL_MANAGE_VEHICLES_DROPDOWN, !this->ShouldShowActionDropdownList());
		this->SetWidgetsDisabledState(this->vehicles.empty() || _local_company != this->vli.company || (IsTopLevelGroupID(this->vli.ToGroupID()) && _settings_client.gui.disable_top_veh_list_mass_actions),
				WID_GL_STOP_ALL,
				WID_GL_START_ALL);

		/* Disable the group specific function when we select the default group or all vehicles */
		GroupID group = this->vli.ToGroupID();
		this->SetWidgetsDisabledState(IsDefaultGroupID(group) || IsAllGroupID(group) || _local_company != this->vli.company,
				WID_GL_DELETE_GROUP,
				WID_GL_RENAME_GROUP,
				WID_GL_LIVERY_GROUP,
				WID_GL_REPLACE_PROTECTION);

		/* Disable remaining buttons for non-local companies
		 * Needed while changing _local_company, eg. by cheats
		 * All procedures (eg. move vehicle to another group)
		 *  verify, whether you are the owner of the vehicle,
		 *  so it doesn't have to be disabled
		 */
		this->SetWidgetsDisabledState(_local_company != this->vli.company,
				WID_GL_CREATE_GROUP,
				WID_GL_AVAILABLE_VEHICLES);

		/* If not a default group and the group has replace protection, show an enabled replace sprite. */
		uint16_t protect_sprite = SPR_GROUP_REPLACE_OFF_TRAIN;
		if (!IsDefaultGroupID(group) && !IsAllGroupID(group) && Group::Get(group)->flags.Test(GroupFlag::ReplaceProtection)) protect_sprite = SPR_GROUP_REPLACE_ON_TRAIN;
		this->GetWidget<NWidgetCore>(WID_GL_REPLACE_PROTECTION)->SetSprite(protect_sprite + to_underlying(this->vli.vtype));

		/* Set text of "group by" dropdown widget. */
		this->GetWidget<NWidgetCore>(WID_GL_GROUP_BY_DROPDOWN)->SetString(std::data(this->vehicle_group_by_names)[this->grouping]);

		/* Set text of "sort by" dropdown widget. */
		this->GetWidget<NWidgetCore>(WID_GL_SORT_BY_DROPDOWN)->SetString(this->GetVehicleSorterNames()[this->vehgroups.SortType()]);

		this->DrawWidgets();
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case WID_GL_ALL_VEHICLES:
				DrawGroupInfo(r.Shrink(0, WidgetDimensions::scaled.framerect.top, 0, 0), ALL_GROUP);
				break;

			case WID_GL_DEFAULT_VEHICLES:
				DrawGroupInfo(r.Shrink(0, WidgetDimensions::scaled.framerect.top, 0, 0), DEFAULT_GROUP);
				break;

			case WID_GL_INFO: {
				const int left  = r.left + WidgetDimensions::scaled.framerect.left + WidgetDimensions::scaled.vsep_wide;
				const int right = r.right - WidgetDimensions::scaled.framerect.right - WidgetDimensions::scaled.vsep_wide;

				int y = r.top + (1 + r.bottom - r.top - (3 * GetCharacterHeight(FontSize::Normal))) / 2;
				DrawString(left, right, y, STR_GROUP_PROFIT_THIS_YEAR, TextColour::Black);
				DrawString(left, right, y, GetString(STR_JUST_CURRENCY_LONG, this->money_this_year), TextColour::Black, AlignmentH::End);

				y += GetCharacterHeight(FontSize::Normal);
				DrawString(left, right, y, STR_GROUP_PROFIT_LAST_YEAR, TextColour::Black);
				DrawString(left, right, y, GetString(STR_JUST_CURRENCY_LONG, this->money_last_year), TextColour::Black, AlignmentH::End);

				y += GetCharacterHeight(FontSize::Normal);
				DrawString(left, right, y, STR_GROUP_OCCUPANCY, TextColour::Black);
				if (this->vehicles.size() > 0) {
					DrawString(left, right, y, GetString(STR_GROUP_OCCUPANCY_VALUE, this->occupancy_ratio), TextColour::Black, AlignmentH::End);
				}

				break;
			}

			case WID_GL_LIST_GROUP: {
				Rect row = r.WithHeight(this->tiny_step_height);

				auto [first, last] = this->group_sb->GetVisibleRangeIterators(this->groups);
				for (auto it = first; it != last; ++it) {
					const Group *g = it->group;
					assert(g->owner == this->owner);

					DrawGroupInfo(row, g->index, it->level_mask, it->indent, g->flags.Test(GroupFlag::ReplaceProtection), g->IsFolded(GroupFoldBits::GroupView) || (std::next(it) != std::end(this->groups) && std::next(it)->indent > it->indent));
					row = row.Translate(0, this->tiny_step_height);
				}
				if ((uint)this->group_sb->GetPosition() + this->group_sb->GetCapacity() > this->groups.size()) {
					DrawGroupInfo(row, NEW_GROUP);
				}
				break;
			}

			case WID_GL_SORT_BY_ORDER:
				this->DrawSortButton(WID_GL_SORT_BY_ORDER, this->vehgroups.IsDescSortOrder());
				break;

			case WID_GL_LIST_VEHICLE:
				if (this->vli.ToGroupID() != ALL_GROUP && this->grouping == GB_NONE) {
					/* Mark vehicles which are in sub-groups (only if we are not using shared order coalescing) */
					Rect mr = r.WithHeight(this->resize.step_height);
					auto [first, last] = this->vscroll->GetVisibleRangeIterators(this->vehgroups);
					for (auto it = first; it != last; ++it) {
						const Vehicle *v = it->GetSingleVehicle();
						if (v->group_id != this->vli.ToGroupID()) {
							GfxFillRect(mr.Shrink(WidgetDimensions::scaled.bevel), GetColourGradient(Colours::Grey, Shade::Dark), FillRectMode::Checker);
						}
						mr = mr.Translate(0, this->resize.step_height);
					}
				}

				this->DrawVehicleListItems(this->vehicle_sel, this->resize.step_height, r);
				break;
		}
	}

	/** Can the vehicles of the selected group be auctioned, or can the current auction be viewed? */
	bool CanAuctionSelectedGroup() const
	{
		if (!CanLocalCompanySellVehicles() || this->vli.company != _local_company) return false;
		const GroupID group = this->vli.ToGroupID();
		return !IsTopLevelGroupID(group) && GetGroupNumVehicle(this->vli.company, group, this->vli.vtype) > 0;
	}

	/** Start configuring an auction of the selected group, or view the current auction of the company. */
	void AuctionSelectedGroup()
	{
		if (!this->CanAuctionSelectedGroup()) return;
		if (GetInfrastructureSaleOffer(this->vli.company).IsActive()) {
			ShowBuyInfrastructureDialog(this->vli.company);
			return;
		}
		if (!IsInfrastructureSharingEnabled(this->vli.vtype)) {
			ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_SELL_VEHICLES), GetEncodedString(STR_ERROR_SELL_INFRASTRUCTURE_NEEDS_SHARING), WarningLevel::Info);
			return;
		}

		this->group_auction = this->vli.ToGroupID();
		const VehicleSaleSurvey survey = SurveyVehiclesForSale(this->vli.company, this->group_auction);
		ShowQuery(
			GetEncodedString(STR_SELL_VEHICLES_BUTTON),
			GetEncodedString(STR_SELL_VEHICLES_QUERY_TEXT, survey.value, GetString(STR_GROUP_NAME, this->group_auction) + '\n' + GetString(STR_BUY_VEHICLES_COUNT, survey.count)),
			this, AuctionGroupCallback);
	}

	/**
	 * Callback of the query to confirm auctioning a group, this then asks for the terms of the auction.
	 * @param win The group window.
	 * @param confirmed Whether the player confirmed the auction.
	 */
	static void AuctionGroupCallback(Window *win, bool confirmed)
	{
		VehicleGroupWindow *w = static_cast<VehicleGroupWindow *>(win);
		if (!confirmed || !CanLocalCompanySellVehicles() || !Group::IsValidID(w->group_auction)) return;
		CloseWindowByClass(WindowClass::QueryString); // Cancel renaming a group.
		w->auction_dialog.Show(w, SurveyVehiclesForSale(w->vli.company, w->group_auction).value);
	}

	static void DeleteGroupCallback(Window *win, bool confirmed)
	{
		if (confirmed) {
			VehicleGroupWindow *w = (VehicleGroupWindow*)win;
			w->vli.SetIndex(ALL_GROUP);
			Command<Commands::DeleteGroup>::Post(STR_ERROR_GROUP_CAN_T_DELETE, w->group_confirm);
		}
	}

	void OnMouseLoop() override
	{
		if (last_overlay_state != ShowCargoIconOverlay()) {
			last_overlay_state = ShowCargoIconOverlay();
			this->SetWidgetDirty(WID_GL_LIST_VEHICLE);
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		switch (widget) {
			case WID_GL_SORT_BY_ORDER: // Flip sorting method ascending/descending
				this->vehgroups.ToggleSortOrder();
				this->vehgroups.ForceResort();
				this->SetDirty();
				break;

			case WID_GL_GROUP_BY_DROPDOWN: // Select grouping option dropdown menu
				ShowDropDownMenu(this, this->vehicle_group_by_names, this->grouping, WID_GL_GROUP_BY_DROPDOWN, 0, 0);
				return;

			case WID_GL_SORT_BY_DROPDOWN: // Select sorting criteria dropdown menu
				ShowDropDownMenu(this, this->GetVehicleSorterNames(), this->vehgroups.SortType(),  WID_GL_SORT_BY_DROPDOWN, 0, this->GetSorterDisableMask(this->vli.vtype));
				return;

			case WID_GL_FILTER_BY_CARGO: { // Select filtering criteria dropdown menu
				static std::string cargo_filter;
				ShowDropDownList(this, this->BuildCargoDropDownList(false), this->cargo_filter_criteria, widget, 0, DropDownOption::Filterable, &cargo_filter);
				break;
			}

			case WID_GL_ALL_VEHICLES: // All vehicles button
				if (!IsAllGroupID(this->vli.ToGroupID())) {
					this->vli.SetIndex(ALL_GROUP);
					this->vehgroups.ForceRebuild();
					this->SetDirty();
				}
				break;

			case WID_GL_DEFAULT_VEHICLES: // Ungrouped vehicles button
				if (!IsDefaultGroupID(this->vli.ToGroupID())) {
					this->vli.SetIndex(DEFAULT_GROUP);
					this->vehgroups.ForceRebuild();
					this->SetDirty();
				}
				break;

			case WID_GL_LIST_GROUP: { // Matrix Group
				auto it = this->group_sb->GetScrolledItemFromWidget(this->groups, pt.y, this, WID_GL_LIST_GROUP);
				if (it == this->groups.end()) return;

				if (it->group->IsFolded(GroupFoldBits::GroupView) || (std::next(it) != std::end(this->groups) && std::next(it)->indent > it->indent)) {
					/* The group has children, check if the user clicked the fold / unfold button. */
					bool rtl = _current_text_dir == TD_RTL;
					Rect r = this->GetWidget<NWidgetCore>(widget)->GetCurrentRect().Shrink(WidgetDimensions::scaled.framerect, RectPadding::zero);
					r = r.Indent(it->indent * WidgetDimensions::scaled.hsep_indent, rtl).WithWidth(this->column_size[VGC_FOLD].width, rtl);
					if (click_count > 1 || r.Contains(pt)) {

						GroupID g = this->vli.ToGroupID();
						if (!IsAllGroupID(g) && !IsDefaultGroupID(g)) {
							do {
								g = Group::Get(g)->parent;
								if (g == it->group->index) {
									this->vli.SetIndex(g);
									break;
								}
							} while (g != GroupID::Invalid());
						}

						ToggleFlag(const_cast<Group *>(it->group)->folded_mask, GroupFoldBits::GroupView);
						this->groups.ForceRebuild();

						this->SetDirty();
						break;
					}
				}

				this->vli.SetIndex(it->group->index);
				this->group_sel = it->group->index;

				SetObjectToPlaceWnd(SPR_CURSOR_MOUSE, PAL_NONE, HT_DRAG, this);

				this->vehgroups.ForceRebuild();
				this->SetDirty();
				break;
			}

			case WID_GL_LIST_VEHICLE: { // Matrix Vehicle
				auto it = this->vscroll->GetScrolledItemFromWidget(this->vehgroups, pt.y, this, WID_GL_LIST_VEHICLE);
				if (it == this->vehgroups.end()) return; // click out of list bound

				const GUIVehicleGroup &vehgroup = *it;

				const Vehicle *v = nullptr;

				switch (this->grouping) {
					case GB_NONE: {
						const Vehicle *v2 = vehgroup.GetSingleVehicle();
						if (VehicleClicked(v2)) break;
						v = v2;
						break;
					}

					case GB_SHARED_ORDERS: {
						assert(vehgroup.NumVehicles() > 0);
						v = vehgroup.vehicles_begin[0];
						/*
						 * No VehicleClicked(v) support for now, because don't want
						 * to enable any contextual actions except perhaps clicking/ctrl-clicking to clone orders.
						 */
						break;
					}

					default:
						NOT_REACHED();
				}
				if (v != nullptr) {
					if (IsCtrlPressed() && IsShiftPressed() && _settings_client.gui.newgrf_developer_tools) {
						::ShowNewGRFInspectWindow(GetGrfSpecFeature(v->type), v->index.base());
					} else if (IsCtrlPressed() && this->grouping == GB_SHARED_ORDERS) {
						ShowOrdersWindow(v);
					} else {
						this->vehicle_sel = v->index;

						if (IsCtrlPressed() && this->grouping == GB_NONE) {
							/*
							 * It only makes sense to select a group if not using shared orders
							 * since two vehicles sharing orders can be from different groups.
							 */
							this->SelectGroup(v->group_id);
						}

						SetObjectToPlaceWnd(SPR_CURSOR_MOUSE, PAL_NONE, HT_DRAG, this);
						SetMouseCursorVehicle(v, EngineImageType::InList);
						_cursor.vehchain = true;

						this->SetDirty();
					}
				}

				break;
			}

			case WID_GL_CREATE_GROUP: { // Create a new group
				Command<Commands::CreateGroup>::Post(STR_ERROR_GROUP_CAN_T_CREATE, CommandCallback::CreateGroup, this->vli.vtype, this->vli.ToGroupID());
				break;
			}

			case WID_GL_DELETE_GROUP: { // Delete the selected group
				this->group_confirm = this->vli.ToGroupID();
				ShowQuery(
					GetEncodedString(STR_QUERY_GROUP_DELETE_CAPTION),
					GetEncodedString(STR_GROUP_DELETE_QUERY_TEXT),
					this, DeleteGroupCallback);
				InvalidateWindowData(WindowClass::TemplateReplacementGuiMain, 0, 0);
				break;
			}

			case WID_GL_RENAME_GROUP: // Rename the selected group
				if (IsCtrlPressed()) {
					this->UpdateVehicleLists();
					if (!this->vehgroups.empty()) {
						std::string name = GenerateAutoNameForVehicleGroup(this->vehgroups[0].vehicles_begin[0]);
						if (!name.empty()) {
							Command<Commands::AlterGroup>::Post(STR_ERROR_GROUP_CAN_T_RENAME, AlterGroupMode::Rename, this->vli.ToGroupID(), GroupID::Invalid(), name);
							return;
						}
					}
				}
				this->ShowRenameGroupWindow(this->vli.ToGroupID(), false);
				break;

			case WID_GL_COLLAPSE_ALL_GROUPS: {
				this->SetAllGroupsFoldState(true);
				break;
			}

			case WID_GL_EXPAND_ALL_GROUPS: {
				this->SetAllGroupsFoldState(false);
				break;
			}


			case WID_GL_LIVERY_GROUP: // Set group livery
				ShowCompanyLiveryWindow(this->owner, this->vli.ToGroupID());
				break;

			case WID_GL_AVAILABLE_VEHICLES:
				ShowBuildVehicleWindow(INVALID_TILE, this->vli.vtype);
				break;

			case WID_GL_MANAGE_VEHICLES_DROPDOWN: {
				DropDownList list = this->BuildActionDropdownList(true, Group::IsValidID(this->vli.ToGroupID()), this->vli.vtype == VehicleType::Train,
						STR_NULL, false, IsTopLevelGroupID(this->vli.ToGroupID()));
				if (this->CanAuctionSelectedGroup()) {
					/* The current auction can always be viewed, this may also be of infrastructure or of another group. */
					const bool auction_active = GetInfrastructureSaleOffer(this->vli.company).IsActive();
					list.push_back(MakeDropDownListDividerItem());
					list.push_back(MakeDropDownListStringItem(auction_active ? STR_COMPANY_INFRASTRUCTURE_VIEW_AUCTION_BUTTON : STR_SELL_VEHICLES_BUTTON, ADI_AUCTION));
				}
				ShowDropDownList(this, std::move(list), -1, WID_GL_MANAGE_VEHICLES_DROPDOWN);
				break;
			}

			case WID_GL_START_ALL:
			case WID_GL_STOP_ALL: { // Start/stop all vehicles of the list
				Command<Commands::MassStartStop>::Post(TileIndex{}, widget == WID_GL_START_ALL, true, this->vli, this->GetCargoFilter());
				break;
			}

			case WID_GL_REPLACE_PROTECTION: {
				const Group *g = Group::GetIfValid(this->vli.ToGroupID());
				if (g != nullptr) {
					Command<Commands::SetGroupFlag>::Post(this->vli.ToGroupID(), GroupFlag::ReplaceProtection, !g->flags.Test(GroupFlag::ReplaceProtection), IsCtrlPressed());
				}
				break;
			}
		}
	}

	void OnDragDrop_Group(Point pt, WidgetID widget)
	{
		const Group *g = Group::GetIfValid(this->group_sel);
		if (g == nullptr) {
			this->group_sel = GroupID::Invalid();
			this->group_over = GroupID::Invalid();
			this->SetDirty();
			return;
		}

		switch (widget) {
			case WID_GL_ALL_VEHICLES: // All vehicles
			case WID_GL_DEFAULT_VEHICLES: // Ungrouped vehicles
				if (g->parent != GroupID::Invalid()) {
					Command<Commands::AlterGroup>::Post(STR_ERROR_GROUP_CAN_T_SET_PARENT, AlterGroupMode::SetParent, this->group_sel, GroupID::Invalid(), {});
				}

				this->group_sel = GroupID::Invalid();
				this->group_over = GroupID::Invalid();
				this->SetDirty();
				break;

			case WID_GL_LIST_GROUP: { // Matrix group
				auto it = this->group_sb->GetScrolledItemFromWidget(this->groups, pt.y, this, WID_GL_LIST_GROUP);
				GroupID new_g = it == this->groups.end() ? GroupID::Invalid() : it->group->index;

				if (this->group_sel != new_g && g->parent != new_g) {
					Command<Commands::AlterGroup>::Post(STR_ERROR_GROUP_CAN_T_SET_PARENT, AlterGroupMode::SetParent, this->group_sel, new_g, {});
				}

				this->group_sel = GroupID::Invalid();
				this->group_over = GroupID::Invalid();
				this->SetDirty();
				break;
			}
		}
	}

	void OnDragDrop_Vehicle(Point pt, WidgetID widget)
	{
		switch (widget) {
			case WID_GL_DEFAULT_VEHICLES: // Ungrouped vehicles
				Command<Commands::AddVehicleToGroup>::Post(STR_ERROR_GROUP_CAN_T_ADD_VEHICLE, DEFAULT_GROUP, this->vehicle_sel, IsCtrlPressed() || this->grouping == GB_SHARED_ORDERS);

				this->vehicle_sel = VehicleID::Invalid();
				this->group_over = GroupID::Invalid();

				this->SetDirty();
				break;

			case WID_GL_LIST_GROUP: { // Matrix group
				const VehicleID vindex = this->vehicle_sel;
				this->vehicle_sel = VehicleID::Invalid();
				this->group_over = GroupID::Invalid();
				this->SetDirty();

				auto it = this->group_sb->GetScrolledItemFromWidget(this->groups, pt.y, this, WID_GL_LIST_GROUP);
				GroupID new_g = it == this->groups.end() ? NEW_GROUP : it->group->index;

				Command<Commands::AddVehicleToGroup>::Post(STR_ERROR_GROUP_CAN_T_ADD_VEHICLE, new_g == NEW_GROUP ? CommandCallback::AddVehicleNewGroup : CommandCallback::None, new_g, vindex, IsCtrlPressed() || this->grouping == GB_SHARED_ORDERS);
				break;
			}

			case WID_GL_LIST_VEHICLE: { // Matrix vehicle
				const VehicleID vindex = this->vehicle_sel;
				this->vehicle_sel = VehicleID::Invalid();
				this->group_over = GroupID::Invalid();
				this->SetDirty();

				auto it = this->vscroll->GetScrolledItemFromWidget(this->vehgroups, pt.y, this, WID_GL_LIST_VEHICLE);
				if (it == this->vehgroups.end()) return; // click out of list bound

				const GUIVehicleGroup &vehgroup = *it;
				switch (this->grouping) {
					case GB_NONE: {
						const Vehicle *v = vehgroup.GetSingleVehicle();
						if (!VehicleClicked(v) && vindex == v->index) {
							ShowVehicleViewWindow(v);
						}
						break;
					}

					case GB_SHARED_ORDERS: {
						if (!VehicleClicked(vehgroup)) {
							const Vehicle *v = vehgroup.vehicles_begin[0];
							if (vindex == v->index) {
								if (vehgroup.NumVehicles() == 1) {
									ShowVehicleViewWindow(v);
								} else {
									ShowVehicleListWindow(v);
								}
							}
						}
						break;
					}

					default:
						NOT_REACHED();
				}
				break;
			}

			case WID_GL_CREATE_GROUP: { // make new group with auto generated vehicle specific name and add vehicle
				const Vehicle *v = Vehicle::Get(vehicle_sel);
				this->vehicle_sel = VehicleID::Invalid();
				this->group_over = GroupID::Invalid();
				this->SetDirty();

				std::string name = GenerateAutoNameForVehicleGroup(v);

				VehicleListType vli_type = VehicleListType::SingleVehicle;
				if (IsCtrlPressed()) {
					vli_type = VehicleListType::VehicleSharedOrders;
					v = v->FirstShared();
				}
				Command<Commands::CreateGroupFromList>::Post(STR_ERROR_GROUP_CAN_T_CREATE, VehicleListIdentifier(vli_type, v->type, v->owner, v->index), CargoFilterCriteria::CF_ANY, name);

				break;
			}
		}
	}

	void OnDragDrop(Point pt, WidgetID widget) override
	{
		if (this->vehicle_sel != VehicleID::Invalid()) OnDragDrop_Vehicle(pt, widget);
		if (this->group_sel != GroupID::Invalid()) OnDragDrop_Group(pt, widget);

		_cursor.vehchain = false;
	}

	void OnQueryTextFinished(std::optional<std::string> str) override
	{
		if (this->auction_dialog.IsActive()) {
			const std::optional<AuctionTerms> terms = this->auction_dialog.OnQueryTextFinished(this, str, STR_ERROR_CAN_T_SELL_VEHICLES);
			if (terms.has_value()) Command<Commands::OfferVehiclesForSale>::Post(STR_ERROR_CAN_T_SELL_VEHICLES, this->group_auction, terms->reserve, terms->minutes);
			return;
		}

		if (str.has_value()) Command<Commands::AlterGroup>::Post(STR_ERROR_GROUP_CAN_T_RENAME, AlterGroupMode::Rename, this->group_rename, GroupID::Invalid(), *str);
		this->group_rename = GroupID::Invalid();
	}

	void OnResize() override
	{
		this->group_sb->SetCapacityFromWidget(this, WID_GL_LIST_GROUP);
		this->vscroll->SetCapacityFromWidget(this, WID_GL_LIST_VEHICLE);
		this->UpdateColumnRects();
	}

	void OnDropdownSelect(WidgetID widget, int index, int) override
	{
		switch (widget) {
			case WID_GL_GROUP_BY_DROPDOWN:
				this->UpdateVehicleGroupBy(static_cast<GroupBy>(index));
				break;

			case WID_GL_SORT_BY_DROPDOWN:
				this->vehgroups.SetSortType(index);
				this->UpdateSortingInterval();
				break;
			case WID_GL_FILTER_BY_CARGO: // Select a cargo filter criteria
				this->SetCargoFilter(static_cast<CargoType>(index));
				break;
			case WID_GL_MANAGE_VEHICLES_DROPDOWN:
				assert(this->ShouldShowActionDropdownList());

				switch (index) {
					case ADI_TEMPLATE_REPLACE: // TemplateReplace Window
						if (vli.vtype == VehicleType::Train) {
							ShowTemplateReplaceWindow();
						}
						break;
					case ADI_REPLACE: // Replace window
						ShowReplaceGroupVehicleWindow(this->vli.ToGroupID(), this->vli.vtype);
						break;
					case ADI_SERVICE: // Send for servicing
						Command<Commands::MassSendVehicleToDepot>::Post(GetCmdSendToDepotMsg(this->vli.vtype), DepotCommandFlag::Service, this->vli, this->GetCargoFilter());
						break;
					case ADI_DEPOT: // Send to Depots
						Command<Commands::MassSendVehicleToDepot>::Post(GetCmdSendToDepotMsg(this->vli.vtype), DepotCommandFlags{}, this->vli, this->GetCargoFilter());
						break;
					case ADI_DEPOT_SELL:
						Command<Commands::MassSendVehicleToDepot>::Post(GetCmdSendToDepotMsg(this->vli.vtype), DepotCommandFlag::Sell, this->vli, this->GetCargoFilter());
						break;
					case ADI_CANCEL_DEPOT:
						Command<Commands::MassSendVehicleToDepot>::Post(GetCmdSendToDepotMsg(this->vli.vtype), DepotCommandFlag::Cancel, this->vli, this->GetCargoFilter());
						break;

					case ADI_ADD_SHARED: // Add shared Vehicles
						assert(Group::IsValidID(this->vli.ToGroupID()));

						Command<Commands::AddSharedVehiclesToGroup>::Post(STR_ERROR_GROUP_CAN_T_ADD_SHARED_VEHICLE, this->vli.ToGroupID(), this->vli.vtype);
						break;
					case ADI_REMOVE_ALL: // Remove all Vehicles from the selected group
						assert(Group::IsValidID(this->vli.ToGroupID()));

						Command<Commands::RemoveAllVehiclesGroup>::Post(STR_ERROR_GROUP_CAN_T_REMOVE_ALL_VEHICLES, this->vli.ToGroupID());
						break;

					case ADI_TRACERESTRICT_SLOT_MGMT: {
						extern void ShowTraceRestrictSlotWindow(CompanyID company, VehicleType vehtype);
						ShowTraceRestrictSlotWindow(this->owner, this->vli.vtype);
						break;
					}

					case ADI_TRACERESTRICT_COUNTER_MGMT: {
						extern void ShowTraceRestrictCounterWindow(CompanyID company);
						ShowTraceRestrictCounterWindow(this->owner);
						break;
					}

					case ADI_AUCTION: // Auction the selected group
						this->AuctionSelectedGroup();
						break;

					case ADI_EXPORT_ORDERS:
						ShowSaveLoadDialog(AbstractFileType::Orderlist, SaveLoadOperation::Save, this->vli);
						break;

					default: NOT_REACHED();
				}
				break;

			default: NOT_REACHED();
		}

		this->SetDirty();
	}

	void OnGameTick() override
	{
		if (this->groups.NeedResort() || this->vehgroups.NeedResort()) {
			this->SetWidgetDirty(WID_GL_LIST_VEHICLE);
		}
		if (!this->vehgroups.NeedRebuild() && this->RecalculateInfoTotals()) {
			this->SetWidgetDirty(WID_GL_INFO);
		}
	}

	void OnPlaceObjectAbort() override
	{
		/* abort drag & drop */
		this->vehicle_sel = VehicleID::Invalid();
		this->DirtyHighlightedGroupWidget();
		this->group_sel = GroupID::Invalid();
		this->group_over = GroupID::Invalid();
		this->SetWidgetDirty(WID_GL_LIST_VEHICLE);
		this->SetVehicleDraggedOverCreateGroupButton(false);
	}

	void SetVehicleDraggedOverCreateGroupButton(bool dragged)
	{
		NWidgetCore *create_group = this->GetWidget<NWidgetCore>(WID_GL_CREATE_GROUP);
		if (dragged && (create_group->type & WWB_PUSHBUTTON)) {
			create_group->type = static_cast<WidgetType>(create_group->type & ~WWB_PUSHBUTTON);
			create_group->SetLowered(true);
			create_group->SetDirty(this);
		} else if (!dragged && !(create_group->type & WWB_PUSHBUTTON)) {
			create_group->type = static_cast<WidgetType>(create_group->type | WWB_PUSHBUTTON);
			create_group->SetLowered(false);
			create_group->SetDirty(this);
		}
	}

	void OnMouseDrag(Point pt, WidgetID widget) override
	{
		if (this->vehicle_sel == VehicleID::Invalid() && this->group_sel == GroupID::Invalid()) return;

		/* A vehicle is dragged over... */
		GroupID new_group_over = GroupID::Invalid();

		bool create_group_drag_over = false;
		switch (widget) {
			case WID_GL_DEFAULT_VEHICLES: // ... the 'default' group.
				new_group_over = DEFAULT_GROUP;
				break;

			case WID_GL_LIST_GROUP: { // ... the list of custom groups.
				auto it = this->group_sb->GetScrolledItemFromWidget(this->groups, pt.y, this, WID_GL_LIST_GROUP);
				new_group_over = it == this->groups.end() ? NEW_GROUP : it->group->index;
				break;
			}

			case WID_GL_CREATE_GROUP: {
				if (this->vehicle_sel != VehicleID::Invalid()) create_group_drag_over = true;
				break;
			}
		}

		this->SetVehicleDraggedOverCreateGroupButton(create_group_drag_over);

		/* Do not highlight when dragging over the current group */
		if (this->vehicle_sel != VehicleID::Invalid()) {
			if (Vehicle::Get(vehicle_sel)->group_id == new_group_over) new_group_over = GroupID::Invalid();
		} else if (this->group_sel != GroupID::Invalid()) {
			if (this->group_sel == new_group_over || Group::Get(this->group_sel)->parent == new_group_over) new_group_over = GroupID::Invalid();
		}

		/* Mark widgets as dirty if the group changed. */
		if (new_group_over != this->group_over) {
			this->DirtyHighlightedGroupWidget();
			this->group_over = new_group_over;
			this->DirtyHighlightedGroupWidget();
		}
	}

	void ShowRenameGroupWindow(GroupID group, bool empty)
	{
		assert(Group::IsValidID(group));
		this->group_rename = group;

		/* Show empty query for new groups */
		std::string str;
		if (!empty) str = GetString(STR_GROUP_NAME, group);

		ShowQueryString(str, STR_GROUP_RENAME_CAPTION, MAX_LENGTH_GROUP_NAME_CHARS, this, CS_ALPHANUMERAL, {QueryStringFlag::EnableDefault, QueryStringFlag::LengthIsInChars});
	}

	/**
	 * Tests whether a given vehicle is selected in the window, and unselects it if necessary.
	 * Called when the vehicle is deleted.
	 * @param vehicle Vehicle that is going to be deleted
	 */
	void UnselectVehicle(VehicleID vehicle)
	{
		if (this->vehicle_sel == vehicle) ResetObjectToPlace();
	}

	/**
	 * Selects the specified group in the list
	 *
	 * @param g_id The ID of the group to be selected
	 */
	void SelectGroup(const GroupID g_id)
	{
		if (g_id == GroupID::Invalid() || g_id == this->vli.ToGroupID()) return;

		this->vli.SetIndex(g_id);
		if (g_id != ALL_GROUP && g_id != DEFAULT_GROUP) {
			const Group *g = Group::Get(g_id);

			auto found = std::ranges::find(this->groups, g, &GUIGroupListItem::group);
			if (found == std::end(this->groups)) {
				/* The group's branch is maybe collapsed, so try to expand it. */
				for (auto pg = Group::GetIfValid(g->parent); pg != nullptr; pg = Group::GetIfValid(pg->parent)) {
					pg->folded_mask &= ~GroupFoldBits::GroupView;
				}
				this->groups.ForceRebuild();
				this->BuildGroupList(this->owner);
				this->group_sb->SetCount(this->groups.size());
				found = std::ranges::find(this->groups, g, &GUIGroupListItem::group);
			}
			if (found != std::end(this->groups)) this->group_sb->ScrollTowards(std::distance(std::begin(this->groups), found));
		}
		this->vehgroups.ForceRebuild();
		this->SetDirty();
	}

	virtual bool OnTooltip(Point pt, WidgetID widget, TooltipCloseCondition close_cond) override
	{
		switch (widget) {
			case WID_GL_RENAME_GROUP:
				GuiShowTooltips(this, GetEncodedString(STR_GROUP_RENAME_TOOLTIP_EXTRA, STR_GROUP_RENAME_TOOLTIP), close_cond);
				return true;

			default:
				return false;
		}
	}
};

/** Window definitions for the vehicle group windows. */
static WindowDesc _vehicle_group_desc[] = {
	{
		__FILE__, __LINE__,
		WindowPosition::Automatic, "list_groups_train", 525, 246,
		WindowClass::TrainList, WindowClass::None,
		{},
		_nested_group_widgets
	},
	{
		__FILE__, __LINE__,
		WindowPosition::Automatic, "list_groups_roadveh", 460, 246,
		WindowClass::RoadVehicleList, WindowClass::None,
		{},
		_nested_group_widgets
	},
	{
		__FILE__, __LINE__,
		WindowPosition::Automatic, "list_groups_ship", 460, 246,
		WindowClass::ShipList, WindowClass::None,
		{},
		_nested_group_widgets
	},
	{
		__FILE__, __LINE__,
		WindowPosition::Automatic, "list_groups_aircraft", 460, 246,
		WindowClass::AircraftList, WindowClass::None,
		{},
		_nested_group_widgets
	},
};

/**
 * Show the group window for the given company and vehicle type.
 * @param company The company to show the window for.
 * @param vehicle_type The type of vehicle to show it for.
 * @param group The group to be selected. Defaults to GroupID::Invalid().
 * @tparam Tneed_existing_window Whether the existing window is needed.
 */
template <bool Tneed_existing_window>
static void ShowCompanyGroupInternal(CompanyID company, VehicleType vehicle_type, GroupID group)
{
	if (!Company::IsValidID(company)) return;

	assert(to_underlying(vehicle_type) < std::size(_vehicle_group_desc));
	VehicleListIdentifier vli(VehicleListType::Group, vehicle_type, company);
	VehicleGroupWindow *w = AllocateWindowDescFront<VehicleGroupWindow, Tneed_existing_window>(_vehicle_group_desc[to_underlying(vehicle_type)], vli.ToWindowNumber(), vli);
	if (w != nullptr) w->SelectGroup(group);
}

/**
 * Show the group window for the given company and vehicle type.
 * @param company The company to show the window for.
 * @param vehicle_type The type of vehicle to show it for.
 * @param group The group to be selected. Defaults to GroupID::Invalid().
 */
void ShowCompanyGroup(CompanyID company, VehicleType vehicle_type, GroupID group)
{
	ShowCompanyGroupInternal<false>(company, vehicle_type, group);
}

/**
 * Show the group window for the given vehicle.
 * @param v The vehicle to show the window for.
 */
void ShowCompanyGroupForVehicle(const Vehicle *v)
{
	ShowCompanyGroupInternal<true>(v->owner, v->type, v->group_id);
}

/**
 * Finds a group list window determined by vehicle type and owner
 * @param vt vehicle type
 * @param owner owner of groups
 * @return pointer to VehicleGroupWindow, nullptr if not found
 */
static inline VehicleGroupWindow *FindVehicleGroupWindow(VehicleType vt, Owner owner)
{
	return dynamic_cast<VehicleGroupWindow *>(FindWindowById(GetWindowClassForVehicleType(vt), VehicleListIdentifier(VehicleListType::Group, vt, owner).ToWindowNumber()));
}

/**
 * Opens a 'Rename group' window for newly created group.
 * @param result Did command succeed?
 * @param new_group ID of the created group.
 * @param vt Vehicle type.
 * @see CmdCreateGroup
 */
void CcCreateGroup(const CommandCost &result, VehicleType vt, GroupID parent_group)
{
	if (result.Failed() || vt >= VehicleType::CompanyEnd) return;

	auto group_id = result.GetResultData<GroupID>();
	if (!group_id.has_value()) return;

	VehicleGroupWindow *w = FindVehicleGroupWindow(vt, _current_company);
	if (w != nullptr) w->ShowRenameGroupWindow(*group_id, true);
}

/**
 * Open rename window after adding a vehicle to a new group via drag and drop.
 * @param result Did command succeed?
 */
void CcAddVehicleNewGroup(const CommandCost &result)
{
	if (result.Failed()) return;

	auto group_id = result.GetResultData<GroupID>();
	if (!group_id.has_value()) return;

	const Group *g = Group::GetIfValid(*group_id);
	if (g != nullptr) {
		CcCreateGroup(result, g->vehicle_type, GroupID::Invalid());
	}
}

/**
 * Removes the highlight of a vehicle in a group window
 * @param *v Vehicle to remove all highlights from
 */
void DeleteGroupHighlightOfVehicle(const Vehicle *v)
{
	/* If we haven't got any vehicles on the mouse pointer, we haven't got any highlighted in any group windows either
	 * If that is the case, we can skip looping though the windows and save time
	 */
	if (_special_mouse_mode != SpecialMouseMode::DragDrop) return;

	VehicleGroupWindow *w = FindVehicleGroupWindow(v->type, v->owner);
	if (w != nullptr) w->UnselectVehicle(v->index);
}
