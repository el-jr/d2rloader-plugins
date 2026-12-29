#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <D2RLPlugin/api.h>
#include "controller_input.h"
#include "native_tooltip.h"
#include "embedded_bar_buttons.h"
#include "embedded_ui_kit.h"
#include "seed_storage.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

static constexpr D2RL::PluginInfo kPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "map-seed-manager",
	.name        = "Map Seed Manager",
	.version     = "3.10.15",
	.author      = "Juni",
	.description = "Global offline map seed bookmarks with custom titles and past 10 recent seeds.",
	.flags       = D2RL::PluginFlags::Client,
	.reserved    = { 0, 0, 0, 0 },
};

static constexpr const char* kBarLocalId    = "SeedBar";
static constexpr const char* kBarFullName   = "map-seed-manager/SeedBar";
static constexpr const char* kModalLocalId  = "SeedModal";
static constexpr const char* kModalFullName = "map-seed-manager/SeedModal";
static constexpr const char* kEventTarget   = "MapSeedMgr";

static constexpr int    kRowsPerPage   = 5;
static constexpr size_t kMaxTitleChars = 32;

// Compact icon buttons right-aligned under PLAY, beside D2RLoader's centered Game Settings gear button.
// Anchored to bottom-center (0.5, 1.0) so alignment holds across all aspect ratios (16:9, 16:10, 21:9, 4:3).
static constexpr char kSeedBarLayoutJson[] = R"json({
  "type": "Panel",
  "name": "map-seed-manager/SeedBar",
  "fields": {
    "priority": 8200,
    "anchor": { "x": 0.5, "y": 1.0 },
    "rect": { "x": -297, "y": -144, "width": 190, "height": 86 }
  },
  "children": [
    {
      "type": "ButtonWidget",
      "name": "RerollBtnOn",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 86, "height": 86 },
        "filename": "d2rloader/map-seed-manager/reroll-btn",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "ButtonWidget",
      "name": "RerollBtnOff",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 86, "height": 86 },
        "filename": "d2rloader/map-seed-manager/reroll-off-btn",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "ButtonWidget",
      "name": "ManageBtnSaved",
      "fields": {
        "rect": { "x": 104, "y": 0, "width": 86, "height": 86 },
        "filename": "d2rloader/map-seed-manager/seeds-saved-btn",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "ButtonWidget",
      "name": "ManageBtnUnsaved",
      "fields": {
        "rect": { "x": 104, "y": 0, "width": 86, "height": 86 },
        "filename": "d2rloader/map-seed-manager/seeds-unsaved-btn",
        "normalFrame": 0,
        "hoveredFrame": 1,
        "pressedFrame": 2,
        "disabledFrame": 3,
        "sound": "cursor_select"
      }
    },
    {
      "type": "Widget",
      "name": "RerollFocusRing",
      "fields": {
        "rect": { "x": 0, "y": 0, "width": 86, "height": 86 },
        "visible": false
      },
      "children": [
        { "type": "RectangleWidget", "name": "RerollRingT", "fields": { "rect": { "x": -3, "y": -3, "width": 92, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "RerollRingB", "fields": { "rect": { "x": -3, "y": 86, "width": 92, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "RerollRingL", "fields": { "rect": { "x": -3, "y": 0,  "width": 3,  "height": 86 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "RerollRingR", "fields": { "rect": { "x": 86, "y": 0,  "width": 3,  "height": 86 }, "color": [0.96, 0.89, 0.62, 0.98] } }
      ]
    },
    {
      "type": "Widget",
      "name": "SeedsFocusRing",
      "fields": {
        "rect": { "x": 104, "y": 0, "width": 86, "height": 86 },
        "visible": false
      },
      "children": [
        { "type": "RectangleWidget", "name": "SeedsRingT", "fields": { "rect": { "x": -3, "y": -3, "width": 92, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "SeedsRingB", "fields": { "rect": { "x": -3, "y": 86, "width": 92, "height": 3 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "SeedsRingL", "fields": { "rect": { "x": -3, "y": 0,  "width": 3,  "height": 86 }, "color": [0.96, 0.89, 0.62, 0.98] } },
        { "type": "RectangleWidget", "name": "SeedsRingR", "fields": { "rect": { "x": 86, "y": 0,  "width": 3,  "height": 86 }, "color": [0.96, 0.89, 0.62, 0.98] } }
      ]
    }
  ]
})json";

// Native 1:1 Blizzard-blended D2R Modal (1818x846 + 15px RGBA drop shadow = 1848x876, compact with zero wasted bottom space)
// Priority 9000 + full-screen 6000x2800 ClickCatcherWidget + dark scrim prevents any click-through to Character Select.
static constexpr char kSeedModalLayoutJson[] = R"json({
  "type": "Panel",
  "name": "map-seed-manager/SeedModal",
  "fields": {
    "anchor": { "x": 0.5, "y": 0.5 },
    "priority": 9000
  },
  "children": [
    {
      "type": "ClickCatcherWidget",
      "name": "ModalClickCatcher",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 }
      }
    },
    {
      "type": "RectangleWidget",
      "name": "ModalScrim",
      "fields": {
        "rect": { "x": -3000, "y": -1400, "width": 6000, "height": 2800 },
        "color": [0.0, 0.0, 0.0, 0.48]
      }
    },
    {
      "type": "ImageWidget",
      "name": "Frame",
      "fields": {
        "rect": { "x": -924, "y": -403 },
        "filename": "d2rloader/map-seed-manager/modal-tall-bg"
      }
    },
    {
      "type": "Widget",
      "name": "Content",
      "fields": {
        "rect": { "x": -909, "y": -388, "width": 1818, "height": 910 }
      },
      "children": [
        {
          "type": "TextBoxWidget",
          "name": "ModalTitle",
          "fields": {
            "rect": { "x": 260, "y": 54, "width": 1298, "height": 56 },
            "text": "MAP SEED MANAGER",
            "style": "$StyleTitleBlock"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ModalCharPrevBtn",
          "fields": {
            "rect": { "x": 68, "y": 133 },
            "filename": "d2rloader/map-seed-manager/btn-prev-char",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CurrentInfo",
          "fields": {
            "rect": { "x": 272, "y": 139, "width": 1274, "height": 44 },
            "text": "Current Seed: --",
            "style": {
              "fontFace": "Formal",
              "pointSize": 25,
              "alignment": { "h": "center", "v": "center" },
              "fontColor": "$FontColorGoldYellow",
              "dropShadow": "$DefaultDropShadow"
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ModalCharNextBtn",
          "fields": {
            "rect": { "x": 1578, "y": 133 },
            "filename": "d2rloader/map-seed-manager/btn-next-char",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "InputBoxBtn",
          "fields": {
            "rect": { "x": 76, "y": 218 },
            "filename": "d2rloader/map-seed-manager/input-box",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "TitleDisplay",
          "fields": {
            "rect": { "x": 106, "y": 224, "width": 1314, "height": 52 },
            "text": "Type a title (e.g. LK 2-Campfire)...",
            "style": {
              "fontFace": "Formal",
              "pointSize": 25,
              "alignment": { "h": "left", "v": "center" },
              "fontColor": "$FontColorWhite",
              "dropShadow": "$DefaultDropShadow"
            }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "SaveFavBtn",
          "fields": {
            "rect": { "x": 1474, "y": 213 },
            "filename": "d2rloader/map-seed-manager/btn-action",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "Save Seed",
            "text/style": {
              "fontFace": "Exocet",
              "pointSize": 24,
              "alignment": { "h": "center", "v": "center" },
              "dropShadow": "$DefaultDropShadow"
            },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "RectangleWidget",
          "name": "ControllerRowHighlight",
          "fields": {
            "rect": { "x": 102, "y": 304, "width": 1614, "height": 70 },
            "color": [0.78, 0.62, 0.24, 0.22]
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row0GemOff",
          "fields": {
            "rect": { "x": 126, "y": 310, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 0
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row0GemOn",
          "fields": {
            "rect": { "x": 126, "y": 310, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 1
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row0Label",
          "fields": {
            "rect": { "x": 188, "y": 311, "width": 646, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 25, "alignment": { "h": "left", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row0Seed",
          "fields": {
            "rect": { "x": 864, "y": 311, "width": 250, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 24, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row0Use",
          "fields": {
            "rect": { "x": 1142, "y": 313 },
            "filename": "d2rloader/map-seed-manager/btn-row-gold",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Use",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row0Edit",
          "fields": {
            "rect": { "x": 1332, "y": 313 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Edit",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row0Del",
          "fields": {
            "rect": { "x": 1522, "y": 313 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Del",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row1GemOff",
          "fields": {
            "rect": { "x": 126, "y": 392, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 0
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row1GemOn",
          "fields": {
            "rect": { "x": 126, "y": 392, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 1
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row1Label",
          "fields": {
            "rect": { "x": 188, "y": 393, "width": 646, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 25, "alignment": { "h": "left", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row1Seed",
          "fields": {
            "rect": { "x": 864, "y": 393, "width": 250, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 24, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row1Use",
          "fields": {
            "rect": { "x": 1142, "y": 395 },
            "filename": "d2rloader/map-seed-manager/btn-row-gold",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Use",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row1Edit",
          "fields": {
            "rect": { "x": 1332, "y": 395 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Edit",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row1Del",
          "fields": {
            "rect": { "x": 1522, "y": 395 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Del",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row2GemOff",
          "fields": {
            "rect": { "x": 126, "y": 474, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 0
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row2GemOn",
          "fields": {
            "rect": { "x": 126, "y": 474, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 1
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row2Label",
          "fields": {
            "rect": { "x": 188, "y": 475, "width": 646, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 25, "alignment": { "h": "left", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row2Seed",
          "fields": {
            "rect": { "x": 864, "y": 475, "width": 250, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 24, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row2Use",
          "fields": {
            "rect": { "x": 1142, "y": 477 },
            "filename": "d2rloader/map-seed-manager/btn-row-gold",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Use",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row2Edit",
          "fields": {
            "rect": { "x": 1332, "y": 477 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Edit",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row2Del",
          "fields": {
            "rect": { "x": 1522, "y": 477 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Del",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row3GemOff",
          "fields": {
            "rect": { "x": 126, "y": 556, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 0
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row3GemOn",
          "fields": {
            "rect": { "x": 126, "y": 556, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 1
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row3Label",
          "fields": {
            "rect": { "x": 188, "y": 557, "width": 646, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 25, "alignment": { "h": "left", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row3Seed",
          "fields": {
            "rect": { "x": 864, "y": 557, "width": 250, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 24, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row3Use",
          "fields": {
            "rect": { "x": 1142, "y": 559 },
            "filename": "d2rloader/map-seed-manager/btn-row-gold",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Use",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row3Edit",
          "fields": {
            "rect": { "x": 1332, "y": 559 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Edit",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row3Del",
          "fields": {
            "rect": { "x": 1522, "y": 559 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Del",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row4GemOff",
          "fields": {
            "rect": { "x": 126, "y": 638, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 0
          }
        },
        {
          "type": "ImageWidget",
          "name": "Row4GemOn",
          "fields": {
            "rect": { "x": 126, "y": 638, "scale": 0.45 },
            "filename": "lobby\\final\\chatgem",
            "frame": 1
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row4Label",
          "fields": {
            "rect": { "x": 188, "y": 639, "width": 646, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 25, "alignment": { "h": "left", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row4Seed",
          "fields": {
            "rect": { "x": 864, "y": 639, "width": 250, "height": 54 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 24, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row4Use",
          "fields": {
            "rect": { "x": 1142, "y": 641 },
            "filename": "d2rloader/map-seed-manager/btn-row-gold",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Use",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$FontColorGoldYellow",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row4Edit",
          "fields": {
            "rect": { "x": 1332, "y": 641 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Edit",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "Row4Del",
          "fields": {
            "rect": { "x": 1522, "y": 641 },
            "filename": "d2rloader/map-seed-manager/btn-row-slate",
            "normalFrame": 0, "pressedFrame": 1, "disabledFrame": 2, "hoveredFrame": 3,
            "textString": "Del",
            "text/style": { "fontFace": "Exocet", "pointSize": 21, "alignment": { "h": "center", "v": "center" }, "dropShadow": "$DefaultDropShadow" },
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "PagePrevBtn",
          "fields": {
            "rect": { "x": 44, "y": 472 },
            "filename": "d2rloader/map-seed-manager/arrow-prev",
            "normalFrame": 0,
            "hoveredFrame": 1,
            "pressedFrame": 2,
            "disabledFrame": 3,
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "PageNextBtn",
          "fields": {
            "rect": { "x": 1720, "y": 472 },
            "filename": "d2rloader/map-seed-manager/arrow-next",
            "normalFrame": 0,
            "hoveredFrame": 1,
            "pressedFrame": 2,
            "disabledFrame": 3,
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row0Time",
          "fields": {
            "rect": { "x": 1518, "y": 313, "width": 182, "height": 52 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 20, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row1Time",
          "fields": {
            "rect": { "x": 1518, "y": 395, "width": 182, "height": 52 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 20, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row2Time",
          "fields": {
            "rect": { "x": 1518, "y": 477, "width": 182, "height": 52 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 20, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row3Time",
          "fields": {
            "rect": { "x": 1518, "y": 559, "width": 182, "height": 52 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 20, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "Row4Time",
          "fields": {
            "rect": { "x": 1518, "y": 641, "width": 182, "height": 52 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 20, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorLightGray", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "ModalFocusTrap",
          "fields": {
            "rect": { "x": 0, "y": 0, "width": 1, "height": 1 },
            "navigation": {
              "up": { "panelBoundary": true },
              "down": { "panelBoundary": true },
              "left": { "panelBoundary": true },
              "right": { "panelBoundary": true }
            }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphLT",
          "fields": {
            "rect": { "x": 68, "y": 118, "width": 64, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphRT",
          "fields": {
            "rect": { "x": 1686, "y": 118, "width": 64, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphRB",
          "fields": {
            "rect": { "x": 1700, "y": 216, "width": 64, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphRowA",
          "fields": {
            "rect": { "x": 1126, "y": 307, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphRowX",
          "fields": {
            "rect": { "x": 1316, "y": 307, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphRowY",
          "fields": {
            "rect": { "x": 1506, "y": 307, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 26, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "ButtonWidget",
          "name": "TabToggleBtn",
          "fields": {
            "rect": { "x": 351, "y": 796 },
            "filename": "Panel\\Modals\\ModalButton",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "Favs / Recent",
            "text/style": "$StyleFEButtonText",
            "textColor": "$LightButtonTextColor",
            "sound": "cursor_menu_select_hd"
          }
        },
        {
          "type": "ButtonWidget",
          "name": "CloseBtn",
          "fields": {
            "rect": { "x": 957, "y": 796 },
            "filename": "Panel\\Modals\\ModalButton",
            "normalFrame": 0,
            "pressedFrame": 1,
            "disabledFrame": 2,
            "hoveredFrame": 3,
            "textString": "Close",
            "text/style": "$StyleFEButtonText",
            "textColor": "$LightButtonTextColor",
            "onClickMessage": "PanelManager:ClosePanel:map-seed-manager/SeedModal",
            "sound": "cursor_close_window_hd"
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphTab",
          "fields": {
            "rect": { "x": 578, "y": 884, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        },
        {
          "type": "TextBoxWidget",
          "name": "CtrlGlyphClose",
          "fields": {
            "rect": { "x": 1184, "y": 884, "width": 56, "height": 48 },
            "text": "",
            "style": { "fontFace": "Formal", "pointSize": 28, "alignment": { "h": "center", "v": "center" }, "fontColor": "$FontColorWhite", "dropShadow": "$DefaultDropShadow" }
          }
        }
      ]
    }
  ]
})json";

const D2RL::ResourceService*    g_resources = nullptr;
const D2RL::PanelService*       g_panels    = nullptr;
const D2RL::WidgetService*      g_widgets   = nullptr;
const D2RL::LifecycleService*   g_lifecycle = nullptr;
const D2RL::SharedEventService* g_shared    = nullptr;
const D2RL::ThreadService*      g_threads   = nullptr;
const D2RL::OverlayService*     g_overlay   = nullptr;
D2RL::Overlay::ListenerHandle   g_tooltipLsn = D2RL::Overlay::InvalidListenerHandle;
NativeTooltip::Renderer         g_ctrlTooltip;
const D2RL::InputService*       g_input     = nullptr;

D2RL::Panels::RegistrationHandle g_barHandle   = D2RL::Panels::InvalidHandle;
D2RL::Panels::RegistrationHandle g_modalHandle = D2RL::Panels::InvalidHandle;

D2RL::Widgets::WidgetHandle g_charSelectPanel = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_barWidget       = D2RL::Widgets::InvalidHandle;
D2RL::Widgets::WidgetHandle g_modalWidget     = D2RL::Widgets::InvalidHandle;

static constexpr char kDefaultConfigToml[] =
	"# Map Seed Manager settings\n"
	"# Restart D2R after editing this file.\n"
	"\n"
	"[map-seed-manager]\n"
	"# Automatically close the Map Seed Manager modal after clicking USE.\n"
	"auto_close_on_use = false\n"
	"\n"
	"# When clicking USE on a seed from a different difficulty (e.g. Hell -> NM),\n"
	"# also switch the character save's active difficulty so D2R keeps the seed.\n"
	"sync_difficulty = true\n"
	"\n"
	"# Number of recent seeds to keep in history (1 to 50).\n"
	"max_recent = 10\n"
	"\n"
	"# Enable gamepad/controller shortcuts (L3 toggle new maps, R3 open modal, D-Pad/A/B/X/Y in modal).\n"
	"controller_enabled = true\n";

bool   g_cfgAutoCloseOnUse    = false;
bool   g_cfgSyncDifficulty    = true;
bool   g_cfgControllerEnabled = true;
size_t g_cfgMaxRecent         = SeedMgr::kMaxRecentSeeds;

ControllerInput::Poller g_controller;
bool                    g_controllerActiveInModal = false;
bool                    g_focusModalOnBind        = false;
int                     g_selectedRow             = 0;
bool                    g_presetPickerOpen        = false;
int                     g_presetPage              = 0;
int                     g_presetRow               = 0;
std::string             g_editingDiff;

static constexpr const char* kSeedNamePresets[] = {
	"Fast LK",
	"Fast Meph",
	"Fast Andy",
	"Fast Andy + Meph",
	"Fast Tist",
	"Fast Countess",
	"Fast Pindle / Eldritch",
	"Fast Ancient Tunnels",
	"Fast Pit",
	"Fast Travincal",
	"Fast Chaos",
	"Fast Baal",
	"Fast Cows",
	"Fast Stony Tomb",
	"Fast Summoner",
};
static constexpr int kSeedNamePresetCount = static_cast<int>(sizeof(kSeedNamePresets) / sizeof(kSeedNamePresets[0]));

std::atomic<bool> g_inGame { false };
std::atomic<bool> g_stopping { false };
std::atomic<bool> g_uiSyncPending { false };
std::atomic<bool> g_modalOpenAtomic { false };
std::atomic<bool> g_titleDirty { false };
std::atomic<bool> g_resetHandles { false };
std::atomic<bool> g_rescanSavesPending { false };
uint64_t          g_lastSyncFrame = 0;
uint64_t          g_postExitRescanFrame = 0;

bool g_modalOpened   = false;
bool g_barShown      = false;
bool g_barNeedsSync  = false;
bool g_modalNeedsSync = false;
int  g_lastIsController = -1;
int  g_modeSwitchResyncTicks = 0;
std::atomic<int> g_seedBarFocusSlot { -1 }; // -1 = none, 0 = Reroll, 1 = Map Seeds
std::atomic<uint64_t> g_suppressSettingsUntilMs { 0 };
std::atomic<bool>     g_allowInternalSettingsOpen { false };

bool g_alwaysGenNewMaps      = false;
bool g_keepMapsPerDifficulty = false;

static constexpr const char* kKeepMapsDisabledTooltip =
	"Disabled - To enable turn off keep maps per difficulty setting";
int  g_lastShownRerollOn     = -1;
int  g_lastShownSeedsSaved   = -1;
bool g_syncToggleFromLoader  = false;

// Frame-driven state machine for toggling D2RLoader's AlwaysGenerateNewMapsToggle.
// IMPORTANT: D2RLoaderSettingsPanel must be visibly open AND populated from d2rloader.toml
// before ApplyAndClose is ever dispatched, otherwise unopened/uninitialized widgets would
// overwrite unrelated settings in d2rloader.toml with defaults (false / slider minimums).
int  g_toggleApplyStage        = 0;
bool g_toggleApplyDesired      = false;
int  g_toggleApplyTicks        = 0;
int  g_toggleApplyVisibleTicks = 0;
int  g_forceCloseSettingsTicks = 0;
int  g_refocusPlayTicks        = 0;

ULONGLONG   g_lastUiMsgTick = 0;
std::string g_lastUiMsgCmd;

static void LoadPluginConfig(const D2RL::PluginContext* ctx) noexcept {
	(void)ctx->EnsureConfig(kDefaultConfigToml);
	char buf[4096] {};
	if (!ctx->ReadConfig(buf, sizeof(buf))) {
		return;
	}
	char* next = nullptr;
	for (char* line = strtok_s(buf, "\r\n", &next); line != nullptr; line = strtok_s(nullptr, "\r\n", &next)) {
		while (*line == ' ' || *line == '\t') ++line;
		if (*line == '\0' || *line == '#' || *line == '[') continue;
		char* eq = std::strchr(line, '=');
		if (eq == nullptr) continue;
		*eq = '\0';
		char* keyEnd = eq;
		while (keyEnd > line && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) *--keyEnd = '\0';
		const char* val = eq + 1;
		while (*val == ' ' || *val == '\t') ++val;
		if (std::strcmp(line, "auto_close_on_use") == 0) {
			g_cfgAutoCloseOnUse = (std::strncmp(val, "true", 4) == 0);
		} else if (std::strcmp(line, "sync_difficulty") == 0) {
			g_cfgSyncDifficulty = (std::strncmp(val, "true", 4) == 0);
		} else if (std::strcmp(line, "max_recent") == 0) {
			long n = std::strtol(val, nullptr, 10);
			if (n < 1) n = 1;
			if (n > 50) n = 50;
			g_cfgMaxRecent = static_cast<size_t>(n);
		} else if (std::strcmp(line, "controller_enabled") == 0) {
			g_cfgControllerEnabled = (std::strncmp(val, "true", 4) == 0);
		}
	}
	D2RL::LogInfoF(ctx, "Map Seed Manager config: auto_close_on_use=%s, sync_difficulty=%s, max_recent=%zu, controller_enabled=%s.",
		g_cfgAutoCloseOnUse ? "true" : "false",
		g_cfgSyncDifficulty ? "true" : "false",
		g_cfgMaxRecent,
		g_cfgControllerEnabled ? "true" : "false");
}

static void ClearCachedWidgetHandles() noexcept {
	g_charSelectPanel     = D2RL::Widgets::InvalidHandle;
	g_barWidget           = D2RL::Widgets::InvalidHandle;
	g_modalWidget         = D2RL::Widgets::InvalidHandle;
	g_lastShownRerollOn   = -1;
	g_lastShownSeedsSaved = -1;
}

static void DispatchAction(const D2RL::PluginContext* ctx, const char* target, const char* command, const char* text = nullptr) noexcept {
	const D2RL::Widgets::UiAction action {
		.structSize = D2RL::Widgets::UiActionSize,
		.flags      = 0,
		.target     = target,
		.command    = command,
		.text       = text,
	};
	(void)g_widgets->dispatchUiAction(ctx, &action);
}

static void RefreshAlwaysGenNewMapsState(const D2RL::PluginContext* /*ctx*/) noexcept {
	// Always trust the persisted D2RLoader TOML config so an uncommitted widget state can never mask real config.
	g_alwaysGenNewMaps      = SeedMgr::ReadAlwaysGenerateNewMapsFromToml(g_alwaysGenNewMaps);
	g_keepMapsPerDifficulty = SeedMgr::ReadKeepMapsPerDifficultyFromToml(g_keepMapsPerDifficulty);
}

static bool IsSettingsPanelVisible(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle settingsPanel) noexcept {
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) return false;
	D2RL::Widgets::State st {};
	if (g_widgets->getWidgetState(ctx, settingsPanel, &st) != D2RL::Widgets::Result::Success) {
		return false;
	}
	return st.visible;
}

// Verify that D2RLoaderSettingsPanel's widgets have been synced from d2rloader.toml across tabs
// before ever calling ApplyAndClose. If any widget disagrees with d2rloader.toml, abort!
static bool VerifySettingsPanelPopulated(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle settingsPanel, const char** outMismatchWidget = nullptr) noexcept {
	if (outMismatchWidget) *outMismatchWidget = nullptr;
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetToggleStateFieldEnd)) return false;

	struct ToggleCheck {
		const char* widgetName;
		const char* section;
		const char* key;
		bool        required;
	};
	static constexpr ToggleCheck kChecks[] = {
		{ "AlwaysGenerateNewMapsToggle", "[d2rloader]",          "always_generate_new_maps", true  },
		{ "SkipTitleScreenToggle",       "[d2rloader]",          "skip_title_screen",        false },
		{ "ShowTcpIpButtonToggle",       "[d2rloader]",          "show_tcpip_button",        false },
		{ "CheckForUpdatesToggle",       "[d2rloader]",          "check_for_updates",        false },
		{ "ShowGroundSocketsToggle",     "[d2rcore.items]",      "show_ground_sockets",      false },
		{ "DisplayItemLevelsToggle",     "[d2rcore.items]",      "display_item_levels",      false },
		{ "ItemStatRangesToggle",        "[d2rcore.items]",      "item_stat_ranges",         false },
		{ "MaximumSocketsToggle",        "[d2rcore.items]",      "maximum_sockets",          false },
		{ "EnableRespecToggle",          "[d2rcore.player]",     "enable_respec",            false },
		{ "BackupsEnabledToggle",        "[d2rloader.backups]",  "enabled",                  false },
		{ "BackupSharedStashesToggle",   "[d2rloader.backups]",  "shared_stashes",           false },
		{ "AllowGlobalExtensionsToggle", "[d2rloader.advanced]", "allow_global_extensions",  false },
		{ "AllowModExtensionsToggle",    "[d2rloader.advanced]", "allow_mod_extensions",     false },
	};

	for (const auto& c : kChecks) {
		bool foundInToml = false;
		const bool expected = SeedMgr::ReadTomlBoolFromSection(c.section, c.key, false, &foundInToml);
		if (!foundInToml) continue;

		D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
		if (g_widgets->findWidget(ctx, settingsPanel, c.widgetName, &h) != D2RL::Widgets::Result::Success ||
		    h == D2RL::Widgets::InvalidHandle) {
			if (c.required) {
				if (outMismatchWidget) *outMismatchWidget = c.widgetName;
				return false;
			}
			continue;
		}
		bool liveState = false;
		if (g_widgets->getToggleState(ctx, h, &liveState) != D2RL::Widgets::Result::Success) {
			if (c.required) {
				if (outMismatchWidget) *outMismatchWidget = c.widgetName;
				return false;
			}
			continue;
		}
		if (liveState != expected) {
			if (outMismatchWidget) *outMismatchWidget = c.widgetName;
			return false;
		}
	}
	return true;
}

static void FocusMainMenuWidget(const D2RL::PluginContext* ctx, const char* preferredName) noexcept;

static bool TryApplyAlwaysGenNewMapsToSettingsPanel(const D2RL::PluginContext* ctx, bool desired, const char** outMismatchWidget = nullptr) noexcept {
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetToggleStateFieldEnd)) return false;
	D2RL::Widgets::WidgetHandle settingsPanel = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "D2RLoaderSettingsPanel", &settingsPanel) != D2RL::Widgets::Result::Success ||
	    settingsPanel == D2RL::Widgets::InvalidHandle) {
		return false;
	}
	// NEVER apply to a closed/unopened D2RLoaderSettingsPanel: its widgets may still hold
	// uninitialized defaults (false / slider minimums) and ApplyAndClose would wipe d2rloader.toml!
	if (!IsSettingsPanelVisible(ctx, settingsPanel)) {
		return false;
	}
	if (!VerifySettingsPanelPopulated(ctx, settingsPanel, outMismatchWidget)) {
		return false;
	}
	D2RL::Widgets::WidgetHandle toggleH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, settingsPanel, "AlwaysGenerateNewMapsToggle", &toggleH) != D2RL::Widgets::Result::Success ||
	    toggleH == D2RL::Widgets::InvalidHandle) {
		return false;
	}
	if (g_widgets->setToggleState(ctx, toggleH, desired) != D2RL::Widgets::Result::Success) {
		return false;
	}
	// SetAlwaysGenerateNewMaps stages the toggle value; ApplyAndClose commits it to live RAM (-resetofflinemaps) & d2rloader.toml.
	DispatchAction(ctx, "D2RLoaderSettingsPanelMessage", "SetAlwaysGenerateNewMaps", nullptr);
	DispatchAction(ctx, "D2RLoaderSettingsPanelMessage", "ApplyAndClose", nullptr);
	if (g_lastIsController == 1 && !g_modalOpened) {
		g_refocusPlayTicks = 10;
		FocusMainMenuWidget(ctx, "QuickPlayButton");
	}
	const bool persisted = (SeedMgr::ReadAlwaysGenerateNewMapsFromToml(!desired) == desired);
	D2RL::LogInfoF(ctx, "Map Seed Manager: synced D2RLoader 'Generate new map layouts' -> %s (persisted=%s).",
		desired ? "ON" : "OFF", persisted ? "true" : "false");
	return persisted;
}

static void UpdateSeedBarUi(const D2RL::PluginContext* ctx) noexcept;

static void RequestSetAlwaysGenNewMaps(const D2RL::PluginContext* ctx, bool desired) noexcept {
	if (g_keepMapsPerDifficulty) {
		UpdateSeedBarUi(ctx);
		return;
	}
	g_alwaysGenNewMaps = desired;
	UpdateSeedBarUi(ctx);
	// Always open D2RLoaderSettingsPanel first if it is not already visibly open & populated,
	// so D2RLoader's OnOpen populates all widgets from d2rloader.toml before ApplyAndClose.
	if (!TryApplyAlwaysGenNewMapsToSettingsPanel(ctx, desired)) {
		g_toggleApplyDesired      = desired;
		g_toggleApplyStage        = 2;
		g_toggleApplyTicks        = 0;
		g_toggleApplyVisibleTicks = 0;
		g_allowInternalSettingsOpen.store(true, std::memory_order_release);
		DispatchAction(ctx, "PanelManager", "OpenPanel", "D2RLoaderSettingsPanel");
		g_allowInternalSettingsOpen.store(false, std::memory_order_release);
	}
}

std::mutex  g_titleMutex;
std::string g_titleDraft;
uint32_t    g_editingSeed = 0; // 0 = active character's seed; non-zero = renaming/favoriting a specific seed
bool        g_titleFocused = false; // true after clicking the title input box (clears placeholder to "|")

SeedMgr::SeedLibrary                g_lib;
std::vector<SeedMgr::CharacterInfo> g_chars;
int                                 g_charIndex  = 0;
bool                                g_showRecent = false;
int                                 g_page       = 0;

static SeedMgr::CharacterInfo* CurrentChar() noexcept {
	if (g_chars.empty()) return nullptr;
	if (g_charIndex < 0 || g_charIndex >= static_cast<int>(g_chars.size())) {
		g_charIndex = 0;
	}
	return &g_chars[static_cast<size_t>(g_charIndex)];
}

static void RefreshCharacters(bool preserveSelection) {
	std::string prevName;
	if (preserveSelection && CurrentChar() != nullptr) {
		prevName = CurrentChar()->name;
	}
	g_chars = SeedMgr::ScanOfflineCharacters();
	g_charIndex = 0;
	if (!prevName.empty()) {
		for (size_t i = 0; i < g_chars.size(); ++i) {
			if (g_chars[i].name == prevName) {
				g_charIndex = static_cast<int>(i);
				break;
			}
		}
	}
}

static void BindClick(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const char* cmd) noexcept {
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, parent, name, &h) == D2RL::Widgets::Result::Success && h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetEventMessage(ctx, h, D2RL::Widgets::EventKind::Click, kEventTarget, cmd);
	}
}

static void BindBarEvents(const D2RL::PluginContext* ctx) noexcept {
	if (g_barWidget == D2RL::Widgets::InvalidHandle) return;
	BindClick(ctx, g_barWidget, "RerollBtnOn", "ToggleNewMaps");
	BindClick(ctx, g_barWidget, "RerollBtnOff", "ToggleNewMaps");
	BindClick(ctx, g_barWidget, "ManageBtnSaved", "OpenModal");
	BindClick(ctx, g_barWidget, "ManageBtnUnsaved", "OpenModal");
}

static void BindModalEvents(const D2RL::PluginContext* ctx) noexcept {
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	BindClick(ctx, g_modalWidget, "ModalCharPrevBtn", "CharPrev");
	BindClick(ctx, g_modalWidget, "ModalCharNextBtn", "CharNext");
	BindClick(ctx, g_modalWidget, "InputBoxBtn", "FocusTitle");
	BindClick(ctx, g_modalWidget, "SaveFavBtn", "SaveFav");
	BindClick(ctx, g_modalWidget, "TabToggleBtn", "TabToggle");
	BindClick(ctx, g_modalWidget, "PagePrevBtn", "PagePrev");
	BindClick(ctx, g_modalWidget, "PageNextBtn", "PageNext");
	for (int r = 0; r < kRowsPerPage; ++r) {
		char wUse[16], cUse[16], wEdit[16], cEdit[16], wDel[16], cDel[16];
		std::snprintf(wUse, sizeof(wUse), "Row%dUse", r);
		std::snprintf(cUse, sizeof(cUse), "Use%d", r);
		std::snprintf(wEdit, sizeof(wEdit), "Row%dEdit", r);
		std::snprintf(cEdit, sizeof(cEdit), "Edit%d", r);
		std::snprintf(wDel, sizeof(wDel), "Row%dDel", r);
		std::snprintf(cDel, sizeof(cDel), "Del%d", r);
		BindClick(ctx, g_modalWidget, wUse, cUse);
		BindClick(ctx, g_modalWidget, wEdit, cEdit);
		BindClick(ctx, g_modalWidget, wDel, cDel);
	}
}

static void SetLabel(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const std::string& text) noexcept {
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, parent, name, &h) == D2RL::Widgets::Result::Success && h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setText(ctx, h, text.c_str());
	}
}

static void SetVisible(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, bool visible) noexcept {
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, parent, name, &h) == D2RL::Widgets::Result::Success && h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetVisible(ctx, h, visible);
	}
}

static void SetRect(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, int32_t x, int32_t y, int32_t w, int32_t h) noexcept {
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetWidgetRectFieldEnd)) return;
	D2RL::Widgets::WidgetHandle wh = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, parent, name, &wh) == D2RL::Widgets::Result::Success && wh != D2RL::Widgets::InvalidHandle) {
		const D2RL::Widgets::Rect r { x, y, w, h };
		g_widgets->setWidgetRect(ctx, wh, &r);
	}
}

static void SetTooltip(const D2RL::PluginContext* ctx, D2RL::Widgets::WidgetHandle parent, const char* name, const std::string& text) noexcept {
	if (!D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceSetTooltipTextFieldEnd)) return;
	D2RL::Widgets::WidgetHandle h = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, parent, name, &h) == D2RL::Widgets::Result::Success && h != D2RL::Widgets::InvalidHandle) {
		g_widgets->setTooltipText(ctx, h, text.c_str());
	}
}

static std::string TruncateText(const std::string& s, size_t maxLen) {
	if (s.size() <= maxLen) return s;
	return s.substr(0, maxLen - 3) + "...";
}

static void UpdateTitleDisplay(const D2RL::PluginContext* ctx) noexcept {
	if (!g_modalOpened || g_modalWidget == D2RL::Widgets::InvalidHandle) return;
	if (g_presetPickerOpen) {
		SetLabel(ctx, g_modalWidget, "TitleDisplay", "Select Preset Name");
		return;
	}
	std::string draft;
	{
		std::lock_guard<std::mutex> lock(g_titleMutex);
		draft = g_titleDraft;
	}
	std::string editingDiff;
	if (g_editingSeed != 0) {
		if (const auto* fav = g_lib.FindFavorite(g_editingSeed); fav != nullptr && !fav->difficulty.empty()) {
			editingDiff = fav->difficulty;
		}
	}
	if (draft.empty()) {
		if (g_titleFocused) {
			SetLabel(ctx, g_modalWidget, "TitleDisplay", "|");
		} else if (g_editingSeed != 0) {
			std::string hint = "Rename " + SeedMgr::FormatSeedHex(g_editingSeed);
			if (!editingDiff.empty()) hint += " [" + editingDiff + "]";
			hint += " -> click SAVE SEED";
			SetLabel(ctx, g_modalWidget, "TitleDisplay", hint);
		} else if (const auto* ch = CurrentChar(); ch != nullptr) {
			const auto* fav = g_lib.FindFavorite(ch->seed);
			if (fav != nullptr) {
				SetLabel(ctx, g_modalWidget, "TitleDisplay",
					"Saved (" + TruncateText(fav->title, 18) + ") - Type title to rename...");
			} else {
				SetLabel(ctx, g_modalWidget, "TitleDisplay",
					"Not Saved - Type title to save " + SeedMgr::FormatSeedHex(ch->seed) + " [" + ch->difficulty + "]...");
			}
		} else {
			SetLabel(ctx, g_modalWidget, "TitleDisplay", "Type a title to save current seed...");
		}
	} else {
		SetLabel(ctx, g_modalWidget, "TitleDisplay", draft + "|");
	}
}

std::string g_lastRerollTip;
std::string g_lastManageTip;

static void UpdateSeedBarUi(const D2RL::PluginContext* ctx) noexcept {
	bool freshlyBound = false;
	if (g_barWidget == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, kBarFullName, &g_barWidget);
		freshlyBound = (g_barWidget != D2RL::Widgets::InvalidHandle);
	}
	if (g_barWidget == D2RL::Widgets::InvalidHandle) {
		g_barNeedsSync = true;
		return;
	}
	if (freshlyBound) {
		BindBarEvents(ctx);
		const int slot = g_seedBarFocusSlot.load(std::memory_order_acquire);
		SetVisible(ctx, g_barWidget, "RerollFocusRing", slot == 0);
		SetVisible(ctx, g_barWidget, "SeedsFocusRing",  slot == 1);
		g_lastShownRerollOn   = -1;
		g_lastShownSeedsSaved = -1;
	}
	g_barNeedsSync = false;

	if (g_keepMapsPerDifficulty) {
		if (g_lastShownRerollOn != 0) {
			SetRect(ctx, g_barWidget, "RerollBtnOn",  -9999, -9999, 0, 0);
			SetRect(ctx, g_barWidget, "RerollBtnOff", 0, 0, 86, 86);
			SetVisible(ctx, g_barWidget, "RerollBtnOn", false);
			SetVisible(ctx, g_barWidget, "RerollBtnOff", true);
			g_lastShownRerollOn = 0;
		}
		if (g_lastShownSeedsSaved != 0) {
			SetRect(ctx, g_barWidget, "ManageBtnSaved",   -9999, -9999, 0, 0);
			SetRect(ctx, g_barWidget, "ManageBtnUnsaved", 104, 0, 86, 86);
			SetVisible(ctx, g_barWidget, "ManageBtnSaved", false);
			SetVisible(ctx, g_barWidget, "ManageBtnUnsaved", true);
			g_lastShownSeedsSaved = 0;
		}
		SetTooltip(ctx, g_barWidget, "RerollBtnOn",      kKeepMapsDisabledTooltip);
		SetTooltip(ctx, g_barWidget, "RerollBtnOff",     kKeepMapsDisabledTooltip);
		SetTooltip(ctx, g_barWidget, "ManageBtnSaved",   kKeepMapsDisabledTooltip);
		SetTooltip(ctx, g_barWidget, "ManageBtnUnsaved", kKeepMapsDisabledTooltip);
		return;
	}

	// Sync "Generate new map layouts" toggle visual state.
	// Move the inactive button off-screen in addition to hiding it because hidden D2R ButtonWidgets still intercept hover/tooltips.
	const int rerollOnInt = g_alwaysGenNewMaps ? 1 : 0;
	if (g_lastShownRerollOn != rerollOnInt) {
		SetRect(ctx, g_barWidget, "RerollBtnOn",  g_alwaysGenNewMaps ? 0 : -9999, g_alwaysGenNewMaps ? 0 : -9999, g_alwaysGenNewMaps ? 86 : 0, g_alwaysGenNewMaps ? 86 : 0);
		SetRect(ctx, g_barWidget, "RerollBtnOff", g_alwaysGenNewMaps ? -9999 : 0, g_alwaysGenNewMaps ? -9999 : 0, g_alwaysGenNewMaps ? 0 : 86, g_alwaysGenNewMaps ? 0 : 86);
		SetVisible(ctx, g_barWidget, "RerollBtnOn", g_alwaysGenNewMaps);
		SetVisible(ctx, g_barWidget, "RerollBtnOff", !g_alwaysGenNewMaps);
		g_lastShownRerollOn = rerollOnInt;
	}
	const std::string rerollTip = g_alwaysGenNewMaps
		? "Generate New Map Layouts: ON\nNew map layout each offline game\nClick to turn OFF"
		: "Generate New Map Layouts: OFF\nKeeps current offline map layout\nClick to turn ON";
	g_lastRerollTip = rerollTip;
	SetTooltip(ctx, g_barWidget, "RerollBtnOn", rerollTip);
	SetTooltip(ctx, g_barWidget, "RerollBtnOff", rerollTip);

	if (g_presetPickerOpen) {
		const int totalPresetPages = (kSeedNamePresetCount + kRowsPerPage - 1) / kRowsPerPage;
		if (g_presetPage >= totalPresetPages) g_presetPage = totalPresetPages - 1;
		if (g_presetPage < 0) g_presetPage = 0;
		const int rowsOnPresetPage = (std::min)(kRowsPerPage, kSeedNamePresetCount - g_presetPage * kRowsPerPage);
		if (g_presetRow >= rowsOnPresetPage) g_presetRow = rowsOnPresetPage - 1;
		if (g_presetRow < 0) g_presetRow = 0;

		char hdr[128] {};
		std::snprintf(hdr, sizeof(hdr), "Select Preset Name (%d/%d)  -  A: Apply  |  B: Back",
			g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "CurrentInfo", hdr);
		SetLabel(ctx, g_modalWidget, "TitleDisplay", "Select Preset Name");
		SetVisible(ctx, g_modalWidget, "SaveFavBtn", false);
		SetVisible(ctx, g_modalWidget, "TabToggleBtn", false);

		char pBuf[64] {};
		std::snprintf(pBuf, sizeof(pBuf), "Presets %d / %d", g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "PageLabel", pBuf);

		for (int r = 0; r < kRowsPerPage; ++r) {
			char lblName[16] {}, seedName[16] {}, gemOffName[16] {}, gemOnName[16] {}, useName[16] {}, editName[16] {}, delName[16] {};
			std::snprintf(lblName, sizeof(lblName), "Row%dLabel", r);
			std::snprintf(seedName, sizeof(seedName), "Row%dSeed", r);
			std::snprintf(gemOffName, sizeof(gemOffName), "Row%dGemOff", r);
			std::snprintf(gemOnName, sizeof(gemOnName), "Row%dGemOn", r);
			std::snprintf(useName, sizeof(useName), "Row%dUse", r);
			std::snprintf(editName, sizeof(editName), "Row%dEdit", r);
			std::snprintf(delName, sizeof(delName), "Row%dDel", r);

			const int idx = g_presetPage * kRowsPerPage + r;
			const bool hasItem = (idx < kSeedNamePresetCount);
			SetVisible(ctx, g_modalWidget, lblName, hasItem);
			SetVisible(ctx, g_modalWidget, seedName, false);
			SetVisible(ctx, g_modalWidget, gemOffName, hasItem);
			SetVisible(ctx, g_modalWidget, gemOnName, false);
			SetVisible(ctx, g_modalWidget, useName, hasItem);
			SetVisible(ctx, g_modalWidget, editName, false);
			SetVisible(ctx, g_modalWidget, delName, false);
			char timeName[16] {};
			std::snprintf(timeName, sizeof(timeName), "Row%dTime", r);
			SetVisible(ctx, g_modalWidget, timeName, false);
			if (hasItem) {
				SetLabel(ctx, g_modalWidget, lblName, kSeedNamePresets[idx]);
			}
		}

		const int rowY = 307 + g_presetRow * 82;
		SetRect(ctx, g_modalWidget, "ControllerRowHighlight", 102, 304 + g_presetRow * 82, 1614, 70);
		SetRect(ctx, g_modalWidget, "CtrlGlyphRowA", 1126, rowY, 56, 48);
		SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphLT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRB",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphTab",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphClose", true);
		return;
	}

	SetVisible(ctx, g_modalWidget, "SaveFavBtn", true);
	SetVisible(ctx, g_modalWidget, "TabToggleBtn", true);

	const auto* ch = CurrentChar();
	if (ch == nullptr) {
		if (g_lastShownSeedsSaved != 0) {
			SetRect(ctx, g_barWidget, "ManageBtnSaved",   -9999, -9999, 0, 0);
			SetRect(ctx, g_barWidget, "ManageBtnUnsaved", 104, 0, 86, 86);
			SetVisible(ctx, g_barWidget, "ManageBtnSaved", false);
			SetVisible(ctx, g_barWidget, "ManageBtnUnsaved", true);
			g_lastShownSeedsSaved = 0;
		}
		g_lastManageTip = "Map Seeds\nNo offline characters found";
		SetTooltip(ctx, g_barWidget, "ManageBtnSaved", g_lastManageTip);
		SetTooltip(ctx, g_barWidget, "ManageBtnUnsaved", g_lastManageTip);
		return;
	}

	const auto* fav = g_lib.FindFavorite(ch->seed);
	// When "Generate new map layouts" is enabled, D2R will roll a fresh map on game launch,
	// so unbind any saved seed visually until the user disables it or clicks USE on a saved seed.
	const bool isSaved = (!g_alwaysGenNewMaps && fav != nullptr);
	const int savedInt = isSaved ? 1 : 0;
	if (g_lastShownSeedsSaved != savedInt) {
		SetRect(ctx, g_barWidget, "ManageBtnSaved",   isSaved ? 104 : -9999, isSaved ? 0 : -9999, isSaved ? 86 : 0, isSaved ? 86 : 0);
		SetRect(ctx, g_barWidget, "ManageBtnUnsaved", isSaved ? -9999 : 104, isSaved ? -9999 : 0, isSaved ? 0 : 86, isSaved ? 0 : 86);
		SetVisible(ctx, g_barWidget, "ManageBtnSaved", isSaved);
		SetVisible(ctx, g_barWidget, "ManageBtnUnsaved", !isSaved);
		g_lastShownSeedsSaved = savedInt;
	}

	const std::string& savedDiff = (fav != nullptr && !fav->difficulty.empty()) ? fav->difficulty : ch->difficulty;
	const std::string manageTip = isSaved
		? (fav->title + " [" + savedDiff + "]")
		: (g_alwaysGenNewMaps
			? ("Unsaved - New Map Each Game (" + ch->difficulty + ")")
			: ("Unsaved - " + ch->difficulty + " (" + SeedMgr::FormatSeedHex(ch->seed) + ")"));
	g_lastManageTip = manageTip;
	SetTooltip(ctx, g_barWidget, "ManageBtnSaved", manageTip);
	SetTooltip(ctx, g_barWidget, "ManageBtnUnsaved", manageTip);
}

static void UpdateSeedModalUi(const D2RL::PluginContext* ctx) noexcept {
	if (!g_modalOpened) return;
	bool freshlyBound = false;
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) {
		g_widgets->findPanel(ctx, kModalFullName, &g_modalWidget);
		freshlyBound = (g_modalWidget != D2RL::Widgets::InvalidHandle);
	}
	if (g_modalWidget == D2RL::Widgets::InvalidHandle) {
		g_modalNeedsSync = true;
		return;
	}
	if (freshlyBound) {
		BindModalEvents(ctx);
		if (g_focusModalOnBind) {
			g_focusModalOnBind = false;
			if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceFocusWidgetFieldEnd)) {
				D2RL::Widgets::WidgetHandle focusH = D2RL::Widgets::InvalidHandle;
				if (g_widgets->findWidget(ctx, g_modalWidget, "ModalFocusTrap", &focusH) == D2RL::Widgets::Result::Success &&
				    focusH != D2RL::Widgets::InvalidHandle) {
					(void)g_widgets->focusWidget(ctx, focusH);
				}
			}
		}
	}
	g_modalNeedsSync = false;

	if (g_presetPickerOpen) {
		const int totalPresetPages = (kSeedNamePresetCount + kRowsPerPage - 1) / kRowsPerPage;
		if (g_presetPage >= totalPresetPages) g_presetPage = totalPresetPages - 1;
		if (g_presetPage < 0) g_presetPage = 0;
		const int rowsOnPresetPage = (std::min)(kRowsPerPage, kSeedNamePresetCount - g_presetPage * kRowsPerPage);
		if (g_presetRow >= rowsOnPresetPage) g_presetRow = rowsOnPresetPage - 1;
		if (g_presetRow < 0) g_presetRow = 0;

		char hdr[128] {};
		std::snprintf(hdr, sizeof(hdr), "Select Preset Name (%d/%d)  -  A: Apply  |  B: Back",
			g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "CurrentInfo", hdr);
		SetLabel(ctx, g_modalWidget, "TitleDisplay", "Select Preset Name");
		SetVisible(ctx, g_modalWidget, "SaveFavBtn", false);
		SetVisible(ctx, g_modalWidget, "TabToggleBtn", false);

		char pBuf[64] {};
		std::snprintf(pBuf, sizeof(pBuf), "Presets %d / %d", g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "PageLabel", pBuf);

		for (int r = 0; r < kRowsPerPage; ++r) {
			char lblName[16] {}, seedName[16] {}, gemOffName[16] {}, gemOnName[16] {}, useName[16] {}, editName[16] {}, delName[16] {};
			std::snprintf(lblName, sizeof(lblName), "Row%dLabel", r);
			std::snprintf(seedName, sizeof(seedName), "Row%dSeed", r);
			std::snprintf(gemOffName, sizeof(gemOffName), "Row%dGemOff", r);
			std::snprintf(gemOnName, sizeof(gemOnName), "Row%dGemOn", r);
			std::snprintf(useName, sizeof(useName), "Row%dUse", r);
			std::snprintf(editName, sizeof(editName), "Row%dEdit", r);
			std::snprintf(delName, sizeof(delName), "Row%dDel", r);

			const int idx = g_presetPage * kRowsPerPage + r;
			const bool hasItem = (idx < kSeedNamePresetCount);
			SetVisible(ctx, g_modalWidget, lblName, hasItem);
			SetVisible(ctx, g_modalWidget, seedName, false);
			SetVisible(ctx, g_modalWidget, gemOffName, hasItem);
			SetVisible(ctx, g_modalWidget, gemOnName, false);
			SetVisible(ctx, g_modalWidget, useName, hasItem);
			SetVisible(ctx, g_modalWidget, editName, false);
			SetVisible(ctx, g_modalWidget, delName, false);
			char timeName[16] {};
			std::snprintf(timeName, sizeof(timeName), "Row%dTime", r);
			SetVisible(ctx, g_modalWidget, timeName, false);
			if (hasItem) {
				SetLabel(ctx, g_modalWidget, lblName, kSeedNamePresets[idx]);
			}
		}

		const int rowY = 307 + g_presetRow * 82;
		SetRect(ctx, g_modalWidget, "ControllerRowHighlight", 102, 304 + g_presetRow * 82, 1614, 70);
		SetRect(ctx, g_modalWidget, "CtrlGlyphRowA", 1126, rowY, 56, 48);
		SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphLT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRB",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphTab",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphClose", true);
		return;
	}

	SetVisible(ctx, g_modalWidget, "SaveFavBtn", true);
	SetVisible(ctx, g_modalWidget, "TabToggleBtn", true);

	const auto* ch = CurrentChar();
	if (g_editingSeed != 0) {
		const auto* fav = g_lib.FindFavorite(g_editingSeed);
		std::string info = "Editing: " + (fav ? TruncateText(fav->title, 22) : SeedMgr::FormatSeedHex(g_editingSeed));
		if (fav && !fav->difficulty.empty()) info += " [" + fav->difficulty + "]";
		info += "  -  Click SAVE SEED";
		SetLabel(ctx, g_modalWidget, "CurrentInfo", info);
	} else if (ch != nullptr) {
		const auto* fav = g_lib.FindFavorite(ch->seed);
		std::string info = "Current Seed: " + ch->name + " [" + ch->difficulty + "]  |  ";
		if (fav != nullptr) {
			info += TruncateText(fav->title, 20) + " (" + SeedMgr::FormatSeedHex(ch->seed) + ")";
		} else {
			info += SeedMgr::FormatSeedHex(ch->seed);
		}
		SetLabel(ctx, g_modalWidget, "CurrentInfo", info);
	} else {
		SetLabel(ctx, g_modalWidget, "CurrentInfo", "No offline characters found");
	}

	UpdateTitleDisplay(ctx);

	const int totalItems = g_showRecent ? static_cast<int>(g_lib.recent.size()) : static_cast<int>(g_lib.favorites.size());
	const int totalPages = (totalItems <= 0) ? 1 : ((totalItems + kRowsPerPage - 1) / kRowsPerPage);
	if (g_page >= totalPages) g_page = totalPages - 1;
	if (g_page < 0) g_page = 0;

	char pageBuf[64] {};
	std::snprintf(pageBuf, sizeof(pageBuf), "%s %d / %d", g_showRecent ? "Recent" : "Page", g_page + 1, totalPages);
	SetLabel(ctx, g_modalWidget, "PageLabel", pageBuf);

	// Enable/disable stash-style page arrows (gold with blue gem when active, grey when at boundary)
	D2RL::Widgets::WidgetHandle prevH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, g_modalWidget, "PagePrevBtn", &prevH) == D2RL::Widgets::Result::Success && prevH != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetEnabled(ctx, prevH, g_page > 0);
	}
	D2RL::Widgets::WidgetHandle nextH = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, g_modalWidget, "PageNextBtn", &nextH) == D2RL::Widgets::Result::Success && nextH != D2RL::Widgets::InvalidHandle) {
		g_widgets->setWidgetEnabled(ctx, nextH, (g_page + 1) < totalPages);
	}

	for (int r = 0; r < kRowsPerPage; ++r) {
		char lblName[16] {}, seedName[16] {}, gemOffName[16] {}, gemOnName[16] {}, useName[16] {}, editName[16] {}, delName[16] {};
		std::snprintf(lblName, sizeof(lblName), "Row%dLabel", r);
		std::snprintf(seedName, sizeof(seedName), "Row%dSeed", r);
		std::snprintf(gemOffName, sizeof(gemOffName), "Row%dGemOff", r);
		std::snprintf(gemOnName, sizeof(gemOnName), "Row%dGemOn", r);
		std::snprintf(useName, sizeof(useName), "Row%dUse", r);
		std::snprintf(editName, sizeof(editName), "Row%dEdit", r);
		std::snprintf(delName, sizeof(delName), "Row%dDel", r);

		const int idx = g_page * kRowsPerPage + r;
		if (idx >= totalItems) {
			if (r == 0 && totalItems == 0) {
				SetLabel(ctx, g_modalWidget, lblName, g_showRecent ? "No recent seeds yet." : "No favorites yet. Type a title above and click SAVE SEED.");
				SetVisible(ctx, g_modalWidget, lblName, true);
			} else {
				SetVisible(ctx, g_modalWidget, lblName, false);
			}
			SetVisible(ctx, g_modalWidget, seedName, false);
			SetVisible(ctx, g_modalWidget, gemOffName, false);
			SetVisible(ctx, g_modalWidget, gemOnName, false);
			SetVisible(ctx, g_modalWidget, useName, false);
			SetVisible(ctx, g_modalWidget, editName, false);
			SetVisible(ctx, g_modalWidget, delName, false);
			char timeName[16] {};
			std::snprintf(timeName, sizeof(timeName), "Row%dTime", r);
			SetVisible(ctx, g_modalWidget, timeName, false);
			continue;
		}

		std::string rowText;
		std::string seedText;
		bool isActive = false;
		if (!g_showRecent) {
			const auto& f = g_lib.favorites[static_cast<size_t>(idx)];
			isActive = (ch != nullptr && ch->seed == f.seed);
			rowText = TruncateText(f.title, 26);
			if (!f.difficulty.empty()) rowText += " [" + f.difficulty + "]";
			seedText = "(" + SeedMgr::FormatSeedHex(f.seed) + ")";
		} else {
			const auto& rec = g_lib.recent[static_cast<size_t>(idx)];
			const auto* fav = g_lib.FindFavorite(rec.seed);
			isActive = (ch != nullptr && ch->seed == rec.seed);
			if (fav != nullptr) {
				rowText = TruncateText(fav->title, 22);
				if (!rec.difficulty.empty()) rowText += " [" + rec.difficulty + "]";
				if (!rec.lastChar.empty()) rowText += " (" + rec.lastChar + ")";
			} else {
				rowText = rec.lastChar.empty() ? std::string("Recent Seed") : rec.lastChar;
				if (!rec.difficulty.empty()) rowText += " [" + rec.difficulty + "]";
			}
			seedText = "(" + SeedMgr::FormatSeedHex(rec.seed) + ")";
		}

		SetLabel(ctx, g_modalWidget, lblName, rowText);
		SetLabel(ctx, g_modalWidget, seedName, seedText);
		SetVisible(ctx, g_modalWidget, lblName, true);
		SetVisible(ctx, g_modalWidget, seedName, true);
		SetVisible(ctx, g_modalWidget, gemOnName, isActive);
		SetVisible(ctx, g_modalWidget, gemOffName, !isActive);
		SetVisible(ctx, g_modalWidget, useName, true);
		SetVisible(ctx, g_modalWidget, editName, true);
		SetVisible(ctx, g_modalWidget, delName, !g_showRecent);
		char timeName[16] {};
		std::snprintf(timeName, sizeof(timeName), "Row%dTime", r);
		if (g_showRecent) {
			const int64_t ts = g_lib.recent[static_cast<size_t>(idx)].timestamp;
			std::string tsStr = "--";
			if (ts > 0) {
				const time_t t = static_cast<time_t>(ts);
				struct tm tmVal {};
				if (localtime_s(&tmVal, &t) == 0) {
					const time_t nowT = std::time(nullptr);
					struct tm nowTm {};
					char buf[32] {};
					if (localtime_s(&nowTm, &nowT) == 0 &&
					    tmVal.tm_year == nowTm.tm_year && tmVal.tm_yday == nowTm.tm_yday) {
						std::strftime(buf, sizeof(buf), "%I:%M %p", &tmVal);
					} else {
						std::strftime(buf, sizeof(buf), "%b %d %H:%M", &tmVal);
					}
					tsStr = buf;
				}
			}
			SetLabel(ctx, g_modalWidget, timeName, tsStr);
			SetVisible(ctx, g_modalWidget, timeName, true);
		} else {
			SetVisible(ctx, g_modalWidget, timeName, false);
		}
	}

	// Controller visual feedback (hidden for Mouse & Keyboard users until a controller is used)
	const int pageStart = g_page * kRowsPerPage;
	int rowsOnPage = totalItems - pageStart;
	if (rowsOnPage < 0) rowsOnPage = 0;
	if (rowsOnPage > kRowsPerPage) rowsOnPage = kRowsPerPage;
	if (rowsOnPage == 0) {
		g_selectedRow = 0;
	} else {
		if (g_selectedRow >= rowsOnPage) g_selectedRow = rowsOnPage - 1;
		if (g_selectedRow < 0) g_selectedRow = 0;
	}

	auto setGlyph = [&](const char* widgetName, D2RL::Input::ControllerButton btn, const char* fallback) {
		char buf[64] = {};
		uint32_t req = 0;
		if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetGlyphTextFieldEnd) &&
		    g_widgets->getGlyphText != nullptr &&
		    g_widgets->getGlyphText(ctx, btn, buf, sizeof(buf), &req) == D2RL::Widgets::Result::Success &&
		    buf[0] != '\0') {
			SetLabel(ctx, g_modalWidget, widgetName, buf);
		} else {
			SetLabel(ctx, g_modalWidget, widgetName, fallback);
		}
	};

	const bool showCtrl = g_cfgControllerEnabled && (g_controllerActiveInModal || g_lastIsController == 1);
	if (showCtrl) {
		setGlyph("CtrlGlyphLT",    D2RL::Input::ControllerButton::LeftTrigger,  "LT");
		setGlyph("CtrlGlyphRT",    D2RL::Input::ControllerButton::RightTrigger, "RT");
		setGlyph("CtrlGlyphRB",    D2RL::Input::ControllerButton::RightBumper,  "RB");
		setGlyph("CtrlGlyphRowA",  D2RL::Input::ControllerButton::A,            "A");
		setGlyph("CtrlGlyphRowX",  D2RL::Input::ControllerButton::X,            "X");
		setGlyph("CtrlGlyphRowY",  D2RL::Input::ControllerButton::Y,            "Y");
		setGlyph("CtrlGlyphTab",   D2RL::Input::ControllerButton::Select,       "View");
		setGlyph("CtrlGlyphClose", D2RL::Input::ControllerButton::B,            "B");

		SetVisible(ctx, g_modalWidget, "CtrlGlyphLT",    true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRT",    true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRB",    true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphTab",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphClose", true);

		if (rowsOnPage > 0) {
			const int rowY = 307 + g_selectedRow * 82;
			SetRect(ctx, g_modalWidget, "ControllerRowHighlight", 102, 304 + g_selectedRow * 82, 1614, 70);
			SetRect(ctx, g_modalWidget, "CtrlGlyphRowA", 1126, rowY, 56, 48);
			SetRect(ctx, g_modalWidget, "CtrlGlyphRowX", 1316, rowY, 56, 48);
			SetRect(ctx, g_modalWidget, "CtrlGlyphRowY", 1506, rowY, 56, 48);
			SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", true);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA", true);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX", true);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY", !g_showRecent);
		} else {
			SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", false);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA", false);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX", false);
			SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY", false);
		}
	} else {
		SetVisible(ctx, g_modalWidget, "CtrlGlyphLT",    false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRT",    false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRB",    false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphTab",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphClose", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY",  false);
		SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", false);
	}
}

static void PerformSaveFavorite(const D2RL::PluginContext* ctx) noexcept {
	uint32_t targetSeed = g_editingSeed;
	std::string targetDiff;
	if (targetSeed == 0) {
		if (const auto* ch = CurrentChar(); ch != nullptr) {
			targetSeed = ch->seed;
			targetDiff = ch->difficulty;
		}
	} else {
		if (const auto* fav = g_lib.FindFavorite(targetSeed); fav != nullptr && !fav->difficulty.empty()) {
			targetDiff = fav->difficulty;
		} else {
			for (const auto& rec : g_lib.recent) {
				if (rec.seed == targetSeed && !rec.difficulty.empty()) {
					targetDiff = rec.difficulty;
					break;
				}
			}
			if (targetDiff.empty() && CurrentChar() != nullptr) {
				targetDiff = CurrentChar()->difficulty;
			}
		}
	}
	if (targetSeed == 0) return;

	std::string title;
	{
		std::lock_guard<std::mutex> lock(g_titleMutex);
		title = g_titleDraft;
		g_titleDraft.clear();
	}

	g_lib.UpsertFavorite(targetSeed, title, targetDiff);
	g_editingSeed = 0;
	g_showRecent = false;
	g_page = 0;
	UpdateSeedBarUi(ctx);
	UpdateSeedModalUi(ctx);
}

static void ApplySeedToCurrentCharacter(const D2RL::PluginContext* ctx, uint32_t targetSeed, const char* label, const std::string& targetDifficulty = {}) noexcept {
	auto* ch = CurrentChar();
	if (ch == nullptr || targetSeed == 0) return;

	const bool seedChanged = (ch->seed != targetSeed);
	const std::string prevDiff = ch->difficulty;
	std::string actualDiff = ch->difficulty;
	bool diffChanged = false;
	const std::string effectiveTargetDiff = g_cfgSyncDifficulty ? targetDifficulty : std::string {};
	if (SeedMgr::WriteD2sSeed(ch->d2sPath, targetSeed, effectiveTargetDiff, &actualDiff, &diffChanged)) {
		ch->seed = targetSeed;
		ch->difficulty = actualDiff;
		if (seedChanged || diffChanged) {
			SeedMgr::ClearCharacterMapCache(ch->name);
		}
		g_lib.RecordRecent(targetSeed, ch->name, ch->difficulty);
		g_editingSeed = 0;
		// If "Generate new map layouts" is enabled, turn it OFF so D2R keeps the seed the user just applied.
		if (g_alwaysGenNewMaps) {
			RequestSetAlwaysGenNewMaps(ctx, false);
		}
		if (diffChanged) {
			D2RL::LogInfoF(ctx, "Map Seed Manager: applied %s (%s) to %s [%s -> %s].",
				SeedMgr::FormatSeedHex(targetSeed).c_str(),
				label != nullptr ? label : "seed",
				ch->name.c_str(),
				prevDiff.c_str(),
				actualDiff.c_str());
		} else {
			D2RL::LogInfoF(ctx, "Map Seed Manager: applied %s (%s) to %s [%s].",
				SeedMgr::FormatSeedHex(targetSeed).c_str(),
				label != nullptr ? label : "seed",
				ch->name.c_str(),
				actualDiff.c_str());
		}
		UpdateSeedBarUi(ctx);
		if (g_cfgAutoCloseOnUse && g_modalOpened) {
			g_panels->closePanel(ctx, g_modalHandle);
			g_modalOpened = false;
			g_modalNeedsSync = false;
			g_modalOpenAtomic.store(false, std::memory_order_release);
		} else {
			UpdateSeedModalUi(ctx);
		}
	} else {
		D2RL::LogErrorF(ctx, "Map Seed Manager: failed to write seed to %s.d2s.", ch->name.c_str());
	}
}

static void CloseSeedModal(const D2RL::PluginContext* ctx) noexcept {
	if (!g_modalOpened) return;
	g_panels->closePanel(ctx, g_modalHandle);
	g_modalOpened = false;
	g_modalNeedsSync = false;
	g_modalOpenAtomic.store(false, std::memory_order_release);
	g_modalWidget = D2RL::Widgets::InvalidHandle;
	g_editingSeed = 0;
	g_controllerActiveInModal = false;
	g_focusModalOnBind = false;
	g_presetPickerOpen = false;

	// Restore native controller focus back to MainMenuPanel's Play button.
	FocusMainMenuWidget(ctx, "QuickPlayButton");
}

static void OpenSeedModal(const D2RL::PluginContext* ctx, bool fromController) noexcept {
	RefreshAlwaysGenNewMapsState(ctx);
	if (g_keepMapsPerDifficulty) {
		UpdateSeedBarUi(ctx);
		return;
	}
	RefreshCharacters(true);
	UpdateSeedBarUi(ctx);
	g_editingSeed = 0;
	g_selectedRow = 0;
	g_presetPickerOpen = false;
	g_presetPage = 0;
	g_presetRow = 0;
	g_controllerActiveInModal = fromController;
	g_focusModalOnBind = fromController;
	{
		std::lock_guard<std::mutex> lock(g_titleMutex);
		g_titleDraft.clear();
	}
	g_modalWidget = D2RL::Widgets::InvalidHandle;
	if (g_panels->openPanel(ctx, g_modalHandle) == D2RL::Panels::Result::Success) {
		g_modalOpened = true;
		g_modalNeedsSync = true;
		g_modalOpenAtomic.store(true, std::memory_order_release);
		UpdateSeedModalUi(ctx);
	}
}

static void PerformQuickSaveCurrentSeed(const D2RL::PluginContext* ctx) noexcept {
	if (g_presetPickerOpen) {
		const int totalPresetPages = (kSeedNamePresetCount + kRowsPerPage - 1) / kRowsPerPage;
		if (g_presetPage >= totalPresetPages) g_presetPage = totalPresetPages - 1;
		if (g_presetPage < 0) g_presetPage = 0;
		const int rowsOnPresetPage = (std::min)(kRowsPerPage, kSeedNamePresetCount - g_presetPage * kRowsPerPage);
		if (g_presetRow >= rowsOnPresetPage) g_presetRow = rowsOnPresetPage - 1;
		if (g_presetRow < 0) g_presetRow = 0;

		char hdr[128] {};
		std::snprintf(hdr, sizeof(hdr), "Select Preset Name (%d/%d)  -  A: Apply  |  B: Back",
			g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "CurrentInfo", hdr);
		SetLabel(ctx, g_modalWidget, "TitleDisplay", "Select Preset Name");
		SetVisible(ctx, g_modalWidget, "SaveFavBtn", false);
		SetVisible(ctx, g_modalWidget, "TabToggleBtn", false);

		char pBuf[64] {};
		std::snprintf(pBuf, sizeof(pBuf), "Presets %d / %d", g_presetPage + 1, totalPresetPages);
		SetLabel(ctx, g_modalWidget, "PageLabel", pBuf);

		for (int r = 0; r < kRowsPerPage; ++r) {
			char lblName[16] {}, seedName[16] {}, gemOffName[16] {}, gemOnName[16] {}, useName[16] {}, editName[16] {}, delName[16] {};
			std::snprintf(lblName, sizeof(lblName), "Row%dLabel", r);
			std::snprintf(seedName, sizeof(seedName), "Row%dSeed", r);
			std::snprintf(gemOffName, sizeof(gemOffName), "Row%dGemOff", r);
			std::snprintf(gemOnName, sizeof(gemOnName), "Row%dGemOn", r);
			std::snprintf(useName, sizeof(useName), "Row%dUse", r);
			std::snprintf(editName, sizeof(editName), "Row%dEdit", r);
			std::snprintf(delName, sizeof(delName), "Row%dDel", r);

			const int idx = g_presetPage * kRowsPerPage + r;
			const bool hasItem = (idx < kSeedNamePresetCount);
			SetVisible(ctx, g_modalWidget, lblName, hasItem);
			SetVisible(ctx, g_modalWidget, seedName, false);
			SetVisible(ctx, g_modalWidget, gemOffName, hasItem);
			SetVisible(ctx, g_modalWidget, gemOnName, false);
			SetVisible(ctx, g_modalWidget, useName, hasItem);
			SetVisible(ctx, g_modalWidget, editName, false);
			SetVisible(ctx, g_modalWidget, delName, false);
			char timeName[16] {};
			std::snprintf(timeName, sizeof(timeName), "Row%dTime", r);
			SetVisible(ctx, g_modalWidget, timeName, false);
			if (hasItem) {
				SetLabel(ctx, g_modalWidget, lblName, kSeedNamePresets[idx]);
			}
		}

		const int rowY = 307 + g_presetRow * 82;
		SetRect(ctx, g_modalWidget, "ControllerRowHighlight", 102, 304 + g_presetRow * 82, 1614, 70);
		SetRect(ctx, g_modalWidget, "CtrlGlyphRowA", 1126, rowY, 56, 48);
		SetVisible(ctx, g_modalWidget, "ControllerRowHighlight", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowA", rowsOnPresetPage > 0);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowX", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRowY", false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphLT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRT",   true);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphRB",   false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphTab",  false);
		SetVisible(ctx, g_modalWidget, "CtrlGlyphClose", true);
		return;
	}

	SetVisible(ctx, g_modalWidget, "SaveFavBtn", true);
	SetVisible(ctx, g_modalWidget, "TabToggleBtn", true);

	const auto* ch = CurrentChar();
	if (ch == nullptr || ch->seed == 0) return;
	const auto* existing = g_lib.FindFavorite(ch->seed);
	const std::string title = (existing != nullptr && !existing->title.empty())
		? existing->title
		: (ch->difficulty + " " + SeedMgr::FormatSeedHex(ch->seed));
	g_lib.UpsertFavorite(ch->seed, title, ch->difficulty);
	g_editingSeed = 0;
	g_showRecent = false;
	g_page = 0;
	g_selectedRow = 0;
	UpdateSeedBarUi(ctx);
	UpdateSeedModalUi(ctx);
}

static void UseRowInModal(const D2RL::PluginContext* ctx, int row) noexcept {
	if (row < 0 || row >= kRowsPerPage) return;
	const int idx = g_page * kRowsPerPage + row;
	if (!g_showRecent && idx < static_cast<int>(g_lib.favorites.size())) {
		const auto& f = g_lib.favorites[static_cast<size_t>(idx)];
		ApplySeedToCurrentCharacter(ctx, f.seed, f.title.c_str(), f.difficulty);
	} else if (g_showRecent && idx < static_cast<int>(g_lib.recent.size())) {
		const auto& r = g_lib.recent[static_cast<size_t>(idx)];
		const auto* fav = g_lib.FindFavorite(r.seed);
		const std::string& diff = (fav != nullptr && !fav->difficulty.empty()) ? fav->difficulty : r.difficulty;
		ApplySeedToCurrentCharacter(ctx, r.seed, "recent", diff);
	}
}

static void DelRowInModal(const D2RL::PluginContext* ctx, int row) noexcept {
	if (row < 0 || row >= kRowsPerPage || g_showRecent) return;
	const int idx = g_page * kRowsPerPage + row;
	if (idx < static_cast<int>(g_lib.favorites.size())) {
		const uint32_t removed = g_lib.favorites[static_cast<size_t>(idx)].seed;
		if (g_editingSeed == removed) g_editingSeed = 0;
		g_lib.RemoveFavorite(removed);
		UpdateSeedBarUi(ctx);
		UpdateSeedModalUi(ctx);
	}
}

static void SetSeedBarFocusSlot(const D2RL::PluginContext* ctx, int slot) noexcept {
	const int prev = g_seedBarFocusSlot.exchange(slot, std::memory_order_acq_rel);
	if (prev == slot && slot == -1) return;
	if (g_barWidget != D2RL::Widgets::InvalidHandle) {
		SetVisible(ctx, g_barWidget, "RerollFocusRing", slot == 0);
		SetVisible(ctx, g_barWidget, "SeedsFocusRing",  slot == 1);
		if (slot >= 0 && D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetScreenRectFieldEnd)) {
			const char* btnName = (slot == 0)
				? (g_alwaysGenNewMaps ? "RerollBtnOn" : "RerollBtnOff")
				: (g_lastShownSeedsSaved == 1 ? "ManageBtnSaved" : "ManageBtnUnsaved");
			const std::string& tip = (slot == 0) ? g_lastRerollTip : g_lastManageTip;
			D2RL::Widgets::WidgetHandle btnH = D2RL::Widgets::InvalidHandle;
			if (!tip.empty() &&
			    g_widgets->findWidget(ctx, g_barWidget, btnName, &btnH) == D2RL::Widgets::Result::Success &&
			    btnH != D2RL::Widgets::InvalidHandle) {
				D2RL::Widgets::ScreenRect sr {};
				if (g_widgets->getWidgetScreenRect(ctx, btnH, &sr) == D2RL::Widgets::Result::Success) {
					D2RL::Widgets::Point uiPt { sr.x + sr.width * 0.5f, sr.y };
					D2RL::Widgets::Point ovPt = uiPt;
					if (D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceUiToOverlayPointFieldEnd) &&
					    g_widgets->uiToOverlayPoint) {
						(void)g_widgets->uiToOverlayPoint(ctx, &uiPt, &ovPt);
					}
					g_ctrlTooltip.Set(true, tip, ovPt.x, ovPt.y);
					return;
				}
			}
		}
		g_ctrlTooltip.Clear();
	} else {
		g_ctrlTooltip.Clear();
	}
}

static bool IsTzBarRingVisible(const D2RL::PluginContext* ctx) noexcept {
	if (!g_widgets || !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) return false;
	D2RL::Widgets::WidgetHandle tzBar = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "terror-zone-manager/TzBar", &tzBar) != D2RL::Widgets::Result::Success ||
	    tzBar == D2RL::Widgets::InvalidHandle) {
		return false;
	}
	D2RL::Widgets::WidgetHandle ring = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findWidget(ctx, tzBar, "TzFocusRing", &ring) == D2RL::Widgets::Result::Success &&
	    ring != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::State st {};
		if (g_widgets->getWidgetState(ctx, ring, &st) == D2RL::Widgets::Result::Success && st.visible) {
			return true;
		}
	}
	return false;
}

static void FocusMainMenuWidget(const D2RL::PluginContext* ctx, const char* preferredName) noexcept {
	if (g_lastIsController != 1 || !g_widgets ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceFocusWidgetFieldEnd)) {
		return;
	}
	D2RL::Widgets::WidgetHandle mainMenu = D2RL::Widgets::InvalidHandle;
	if (g_widgets->findPanel(ctx, "MainMenuPanel", &mainMenu) == D2RL::Widgets::Result::Success &&
	    mainMenu != D2RL::Widgets::InvalidHandle) {
		D2RL::Widgets::WidgetHandle targetH = D2RL::Widgets::InvalidHandle;
		if (!preferredName ||
		    g_widgets->findWidget(ctx, mainMenu, preferredName, &targetH) != D2RL::Widgets::Result::Success ||
		    targetH == D2RL::Widgets::InvalidHandle) {
			if (g_widgets->findWidget(ctx, mainMenu, "D2RLoaderSettingsButton", &targetH) != D2RL::Widgets::Result::Success ||
			    targetH == D2RL::Widgets::InvalidHandle) {
				g_widgets->findWidget(ctx, mainMenu, "QuickPlayButton", &targetH);
			}
		}
		if (targetH != D2RL::Widgets::InvalidHandle) {
			(void)g_widgets->focusWidget(ctx, targetH);
		}
	}
}

static void PollControllerOnUiThread(const D2RL::PluginContext* ctx) noexcept {
	static bool g_prevTzRingVisible = false;

	auto clearNativeFocus = [&]() {
		if (g_widgets && D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceClearFocusFieldEnd)) {
			(void)g_widgets->clearFocus(ctx);
		}
	};

	if (!g_cfgControllerEnabled || !g_controller.IsAvailable()) {
		SetSeedBarFocusSlot(ctx, -1);
		g_prevTzRingVisible = false;
		return;
	}

	const bool curTzRingVisible = IsTzBarRingVisible(ctx);
	const bool tzRingActive     = curTzRingVisible || g_prevTzRingVisible;
	g_prevTzRingVisible         = curTzRingVisible;

	// Check whether D2R's native controller focus is currently on D2RLoaderSettingsButton
	bool hasFocus      = false;
	bool onSettingsBtn = false;
	const bool canUseBarFocus = (!g_modalOpened && g_lastIsController == 1 &&
	                             g_barWidget != D2RL::Widgets::InvalidHandle &&
	                             D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetUiFocusFieldEnd));
	if (canUseBarFocus) {
		D2RL::Widgets::UiFocus focus {};
		focus.structSize = D2RL::Widgets::UiFocusSize;
		if (g_widgets->getUiFocus(ctx, &focus) == D2RL::Widgets::Result::Success &&
		    (focus.focused.flags & D2RL::Widgets::FocusPresent) != 0) {
			hasFocus = true;
			if (std::strcmp(focus.focused.widgetName, "D2RLoaderSettingsButton") == 0) {
				onSettingsBtn = true;
			}
		}
	}
	if (!canUseBarFocus || (hasFocus && !onSettingsBtn)) {
		SetSeedBarFocusSlot(ctx, -1);
	}

	if (!g_controller.Poll(g_lastSyncFrame) || !g_controller.AnyPressed()) return;

	if (!g_modalOpened) {
		if (g_keepMapsPerDifficulty) {
			SetSeedBarFocusSlot(ctx, -1);
			return;
		}
		const int slot = g_seedBarFocusSlot.load(std::memory_order_acquire);
		if (canUseBarFocus && (onSettingsBtn || slot >= 0)) {
			if (slot == -1) {
				if (onSettingsBtn && g_controller.Pressed(ControllerInput::kBtnDpadRight) && !tzRingActive) {
					SetSeedBarFocusSlot(ctx, 0);
					clearNativeFocus();
					return;
				}
			} else if (slot == 0) {
				if (g_controller.Pressed(ControllerInput::kBtnDpadRight)) {
					SetSeedBarFocusSlot(ctx, 1);
					clearNativeFocus();
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnDpadLeft) ||
				           g_controller.Pressed(ControllerInput::kBtnB)) {
					SetSeedBarFocusSlot(ctx, -1);
					FocusMainMenuWidget(ctx, "D2RLoaderSettingsButton");
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
					SetSeedBarFocusSlot(ctx, -1);
					FocusMainMenuWidget(ctx, "QuickPlayButton");
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
					g_suppressSettingsUntilMs.store(GetTickCount64() + 500, std::memory_order_release);
					SetSeedBarFocusSlot(ctx, -1);
					RequestSetAlwaysGenNewMaps(ctx, !g_alwaysGenNewMaps);
					// Do not focus QuickPlayButton synchronously on the same frame as BtnA,
					// otherwise D2R's native handler activates Play and opens the difficulty selector.
					// TryApplyAlwaysGenNewMapsToSettingsPanel schedules g_refocusPlayTicks after closing.
					return;
				}
			} else if (slot == 1) {
				if (g_controller.Pressed(ControllerInput::kBtnDpadLeft)) {
					SetSeedBarFocusSlot(ctx, 0);
					clearNativeFocus();
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnB)) {
					SetSeedBarFocusSlot(ctx, -1);
					FocusMainMenuWidget(ctx, "D2RLoaderSettingsButton");
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
					SetSeedBarFocusSlot(ctx, -1);
					FocusMainMenuWidget(ctx, "QuickPlayButton");
					return;
				} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
					g_suppressSettingsUntilMs.store(GetTickCount64() + 500, std::memory_order_release);
					SetSeedBarFocusSlot(ctx, -1);
					OpenSeedModal(ctx, true);
					return;
				}
			}
		}
		if (g_controller.Pressed(ControllerInput::kBtnLeftThumb)) {
			RequestSetAlwaysGenNewMaps(ctx, !g_alwaysGenNewMaps);
		} else if (g_controller.Pressed(ControllerInput::kBtnRightThumb)) {
			SetSeedBarFocusSlot(ctx, -1);
			OpenSeedModal(ctx, true);
		}
		return;
	}

	if (!g_controllerActiveInModal) {
		g_controllerActiveInModal = true;
		g_modalNeedsSync = true;
	}

	if (g_presetPickerOpen) {
		const int totalPresetPages = (kSeedNamePresetCount + kRowsPerPage - 1) / kRowsPerPage;
		const int rowsOnPresetPage = (std::min)(kRowsPerPage, kSeedNamePresetCount - g_presetPage * kRowsPerPage);
		if (g_controller.Pressed(ControllerInput::kBtnB)) {
			g_presetPickerOpen = false;
			g_editingSeed = 0;
			UpdateSeedModalUi(ctx);
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
			if (rowsOnPresetPage > 0) {
				g_presetRow = (g_presetRow - 1 + rowsOnPresetPage) % rowsOnPresetPage;
				UpdateSeedModalUi(ctx);
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadDown)) {
			if (rowsOnPresetPage > 0) {
				g_presetRow = (g_presetRow + 1) % rowsOnPresetPage;
				UpdateSeedModalUi(ctx);
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadLeft) || g_controller.Pressed(ControllerInput::kBtnLeftTrigger)) {
			if (g_presetPage > 0) {
				--g_presetPage;
				g_presetRow = 0;
				UpdateSeedModalUi(ctx);
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnDpadRight) || g_controller.Pressed(ControllerInput::kBtnRightTrigger)) {
			if (g_presetPage + 1 < totalPresetPages) {
				++g_presetPage;
				g_presetRow = 0;
				UpdateSeedModalUi(ctx);
			}
		} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
			const int idx = g_presetPage * kRowsPerPage + g_presetRow;
			if (idx >= 0 && idx < kSeedNamePresetCount && g_editingSeed != 0) {
				g_lib.UpsertFavorite(g_editingSeed, kSeedNamePresets[idx], g_editingDiff);
			}
			g_presetPickerOpen = false;
			g_editingSeed = 0;
			UpdateSeedBarUi(ctx);
			UpdateSeedModalUi(ctx);
		}
		return;
	}

	if (g_controller.Pressed(ControllerInput::kBtnB)) {
		CloseSeedModal(ctx);
		return;
	}

	const int totalItems = g_showRecent ? static_cast<int>(g_lib.recent.size()) : static_cast<int>(g_lib.favorites.size());
	const int totalPages = (totalItems <= 0) ? 1 : ((totalItems + kRowsPerPage - 1) / kRowsPerPage);
	int rowsOnPage = totalItems - g_page * kRowsPerPage;
	if (rowsOnPage < 0) rowsOnPage = 0;
	if (rowsOnPage > kRowsPerPage) rowsOnPage = kRowsPerPage;

	if (g_controller.Pressed(ControllerInput::kBtnDpadUp)) {
		if (rowsOnPage > 0) {
			g_selectedRow = (g_selectedRow - 1 + rowsOnPage) % rowsOnPage;
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnDpadDown)) {
		if (rowsOnPage > 0) {
			g_selectedRow = (g_selectedRow + 1) % rowsOnPage;
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnDpadLeft)) {
		if (g_page > 0) {
			--g_page;
			g_selectedRow = 0;
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnDpadRight)) {
		if (g_page + 1 < totalPages) {
			++g_page;
			g_selectedRow = 0;
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnLeftTrigger) || g_controller.Pressed(ControllerInput::kBtnLeftShoulder)) {
		if (!g_chars.empty()) {
			g_charIndex = (g_charIndex - 1 + static_cast<int>(g_chars.size())) % static_cast<int>(g_chars.size());
			g_editingSeed = 0;
			UpdateSeedBarUi(ctx);
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnRightTrigger)) {
		if (!g_chars.empty()) {
			g_charIndex = (g_charIndex + 1) % static_cast<int>(g_chars.size());
			g_editingSeed = 0;
			UpdateSeedBarUi(ctx);
			UpdateSeedModalUi(ctx);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnRightShoulder)) {
		PerformQuickSaveCurrentSeed(ctx);
	} else if (g_controller.Pressed(ControllerInput::kBtnBack)) {
		g_showRecent = !g_showRecent;
		g_page = 0;
		g_selectedRow = 0;
		g_editingSeed = 0;
		UpdateSeedModalUi(ctx);
	} else if (g_controller.Pressed(ControllerInput::kBtnX)) {
		if (rowsOnPage > 0) {
			const size_t idx = static_cast<size_t>(g_page * kRowsPerPage + g_selectedRow);
			if (!g_showRecent && idx < g_lib.favorites.size()) {
				g_editingSeed = g_lib.favorites[idx].seed;
				g_editingDiff = g_lib.favorites[idx].difficulty;
				g_presetPickerOpen = true;
				g_presetPage = 0;
				g_presetRow = 0;
				UpdateSeedModalUi(ctx);
			} else if (g_showRecent && idx < g_lib.recent.size()) {
				g_editingSeed = g_lib.recent[idx].seed;
				g_editingDiff = g_lib.recent[idx].difficulty;
				g_presetPickerOpen = true;
				g_presetPage = 0;
				g_presetRow = 0;
				UpdateSeedModalUi(ctx);
			}
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnA)) {
		if (rowsOnPage > 0) {
			UseRowInModal(ctx, g_selectedRow);
		}
	} else if (g_controller.Pressed(ControllerInput::kBtnY)) {
		if (!g_showRecent && rowsOnPage > 0) {
			DelRowInModal(ctx, g_selectedRow);
		}
	}
}

static char TranslateVirtualKeyToChar(uint32_t vk) noexcept {
	const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	const bool caps  = (GetKeyState(VK_CAPITAL) & 0x0001) != 0;

	if (vk >= 'A' && vk <= 'Z') {
		const bool upper = shift ^ caps;
		return static_cast<char>(upper ? vk : (vk - 'A' + 'a'));
	}
	if (vk >= '0' && vk <= '9') {
		if (!shift) return static_cast<char>(vk);
		static constexpr char kShiftDigits[] = ")!@#$%^&*(";
		return kShiftDigits[vk - '0'];
	}
	if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
		return static_cast<char>('0' + (vk - VK_NUMPAD0));
	}
	switch (vk) {
		case VK_SPACE:      return ' ';
		case VK_OEM_MINUS:  return shift ? '_' : '-';
		case VK_OEM_PLUS:   return shift ? '+' : '=';
		case VK_OEM_PERIOD: return '.';
		case VK_OEM_COMMA:  return ',';
		case VK_OEM_2:      return '/';
		case VK_OEM_7:      return '\'';
		case VK_OEM_1:      return shift ? ':' : ';';
		case VK_SUBTRACT:   return '-';
		case VK_ADD:        return '+';
		default:            return 0;
	}
}

static auto __cdecl OnKeyEvent(const D2RL::PluginContext*, const D2RL::Input::KeyEvent* event, void*) noexcept -> D2RL::Input::KeyEventResult {
	if (event == nullptr || !g_modalOpenAtomic.load(std::memory_order_acquire)) {
		return D2RL::Input::KeyEventResult::Continue;
	}

	const uint32_t vk = event->virtualKey;
	if (vk == VK_ESCAPE) {
		return D2RL::Input::KeyEventResult::Continue;
	}
	if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
	    vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
	    vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU || vk == VK_CAPITAL) {
		return D2RL::Input::KeyEventResult::Continue;
	}

	if (event->kind == D2RL::Input::KeyEventKind::Down) {
		if (vk == VK_RETURN) {
			return D2RL::Input::KeyEventResult::Block;
		}
		if (vk == VK_BACK) {
			std::lock_guard<std::mutex> lock(g_titleMutex);
			if (!g_titleDraft.empty()) {
				g_titleDraft.pop_back();
				g_titleDirty.store(true, std::memory_order_release);
			}
			return D2RL::Input::KeyEventResult::Block;
		}
		const char ch = TranslateVirtualKeyToChar(vk);
		if (ch != 0) {
			std::lock_guard<std::mutex> lock(g_titleMutex);
			if (g_titleDraft.size() < kMaxTitleChars) {
				g_titleDraft.push_back(ch);
				g_titleDirty.store(true, std::memory_order_release);
			}
			return D2RL::Input::KeyEventResult::Block;
		}
	}

	return D2RL::Input::KeyEventResult::Block;
}

static void SyncMainMenuOnUiThread(const D2RL::PluginContext* ctx, void*) noexcept {
	g_uiSyncPending.store(false, std::memory_order_release);
	if (ctx == nullptr || g_stopping.load(std::memory_order_acquire)) return;

	if (g_resetHandles.exchange(false, std::memory_order_acq_rel)) {
		ClearCachedWidgetHandles();
		g_lastIsController = -1;
		g_modeSwitchResyncTicks = 0;
	}

	// Detect live M&K <-> Controller input mode switches: D2R reloads panel layouts and
	// recreates widgets from JSON, wiping runtime-bound Click event messages and handles.
	if (D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceGetUiStateFieldEnd)) {
		D2RL::Panels::UiState uiState {};
		uiState.structSize = D2RL::Panels::UiStateSize;
		if (g_panels->getUiState(ctx, &uiState) == D2RL::Panels::Result::Success) {
			const int curController = (uiState.flags & D2RL::Panels::UiControllerInput) != 0 ? 1 : 0;
			if (g_lastIsController != -1 && curController != g_lastIsController) {
				ClearCachedWidgetHandles();
				g_controllerActiveInModal = (curController == 1);
				g_barNeedsSync = true;
				g_modalNeedsSync = true;
				g_modeSwitchResyncTicks = 6;
			}
			g_lastIsController = curController;
		}
	}
	if (g_modeSwitchResyncTicks > 0) {
		--g_modeSwitchResyncTicks;
		ClearCachedWidgetHandles();
		g_barNeedsSync = true;
		g_modalNeedsSync = true;
	}

	// Complete deferred D2RLoaderSettingsPanel toggle sync after panel is visibly open & populated
	if (g_toggleApplyStage != 0) {
		++g_toggleApplyTicks;
		D2RL::Widgets::WidgetHandle sp = D2RL::Widgets::InvalidHandle;
		const bool spVisible = (g_widgets->findPanel(ctx, "D2RLoaderSettingsPanel", &sp) == D2RL::Widgets::Result::Success &&
		                        sp != D2RL::Widgets::InvalidHandle &&
		                        IsSettingsPanelVisible(ctx, sp));
		if (spVisible) {
			++g_toggleApplyVisibleTicks;
		}
		const char* mismatchWidget = nullptr;
		if (g_toggleApplyVisibleTicks >= 2 && TryApplyAlwaysGenNewMapsToSettingsPanel(ctx, g_toggleApplyDesired, &mismatchWidget)) {
			// ApplyAndClose already closes D2RLoaderSettingsPanel; close explicitly just in case.
			if (g_toggleApplyStage == 2) {
				DispatchAction(ctx, "PanelManager", "ClosePanel", "D2RLoaderSettingsPanel");
				g_forceCloseSettingsTicks = 6;
			}
			g_toggleApplyStage        = 0;
			g_toggleApplyTicks        = 0;
			g_toggleApplyVisibleTicks = 0;
			g_barNeedsSync            = true;
		} else if (g_toggleApplyStage == 2 && g_toggleApplyTicks >= 20) {
			D2RL::LogWarnF(ctx, "Map Seed Manager: aborted 'Generate new map layouts' sync to protect d2rloader.toml (panel visible=%s, mismatch=%s).",
				spVisible ? "true" : "false", mismatchWidget ? mismatchWidget : "none");
			DispatchAction(ctx, "D2RLoaderSettingsPanelMessage", "DiscardAndClose", nullptr);
			DispatchAction(ctx, "PanelManager", "ClosePanel", "D2RLoaderSettingsPanel");
			g_toggleApplyStage        = 0;
			g_toggleApplyTicks        = 0;
			g_toggleApplyVisibleTicks = 0;
			RefreshAlwaysGenNewMapsState(ctx);
			g_barNeedsSync            = true;
			if (g_lastIsController == 1 && !g_modalOpened) {
				g_refocusPlayTicks = 10;
			}
		}
	}

	if (g_forceCloseSettingsTicks > 0) {
		D2RL::Widgets::WidgetHandle sp = D2RL::Widgets::InvalidHandle;
		const bool spOpen = (g_widgets->findPanel(ctx, "D2RLoaderSettingsPanel", &sp) == D2RL::Widgets::Result::Success &&
		                     sp != D2RL::Widgets::InvalidHandle && IsSettingsPanelVisible(ctx, sp));
		if (spOpen) {
			DispatchAction(ctx, "PanelManager", "ClosePanel", "D2RLoaderSettingsPanel");
			--g_forceCloseSettingsTicks;
		} else {
			g_forceCloseSettingsTicks = 0;
		}
	}

	if (g_refocusPlayTicks > 0) {
		D2RL::Widgets::WidgetHandle sp = D2RL::Widgets::InvalidHandle;
		const bool spOpen = (g_widgets->findPanel(ctx, "D2RLoaderSettingsPanel", &sp) == D2RL::Widgets::Result::Success &&
		                     sp != D2RL::Widgets::InvalidHandle && IsSettingsPanelVisible(ctx, sp));
		if (!spOpen) {
			--g_refocusPlayTicks;
			if (g_lastIsController == 1 && !g_modalOpened) {
				FocusMainMenuWidget(ctx, "QuickPlayButton");
			}
		}
	}

	if (g_rescanSavesPending.exchange(false, std::memory_order_acq_rel)) {
		RefreshCharacters(false);
		if (const auto* ch = CurrentChar(); ch != nullptr) {
			g_lib.RecordRecent(ch->seed, ch->name, ch->difficulty);
		}
		RefreshAlwaysGenNewMapsState(ctx);
		g_barNeedsSync = true;
		if (!g_inGame.load(std::memory_order_acquire)) {
			// Schedule one extra rescan shortly after returning to Character Select in case D2R was still flushing .d2s.
			g_postExitRescanFrame = g_lastSyncFrame + 25;
		}
	} else if (g_postExitRescanFrame != 0 && g_lastSyncFrame >= g_postExitRescanFrame && !g_inGame.load(std::memory_order_acquire)) {
		g_postExitRescanFrame = 0;
		RefreshCharacters(true);
		if (const auto* ch = CurrentChar(); ch != nullptr) {
			g_lib.RecordRecent(ch->seed, ch->name, ch->difficulty);
		}
		g_barNeedsSync = true;
	}

	if (g_syncToggleFromLoader) {
		g_syncToggleFromLoader = false;
		RefreshAlwaysGenNewMapsState(ctx);
		if (g_keepMapsPerDifficulty && g_modalOpened) {
			CloseSeedModal(ctx);
		}
		g_barNeedsSync = true;
	}

	if (g_modalOpened) {
		D2RL::Panels::PanelInfo info {};
		info.structSize = D2RL::Panels::PanelInfoSize;
		if (g_panels->getPanelInfo(ctx, g_modalHandle, &info) == D2RL::Panels::Result::Success &&
		    info.presentationState != D2RL::Panels::PresentationState::Open) {
			g_modalOpened = false;
			g_modalNeedsSync = false;
			g_modalOpenAtomic.store(false, std::memory_order_release);
			g_modalWidget = D2RL::Widgets::InvalidHandle;
			g_editingSeed = 0;
		}
	}

	if (g_modalOpened && g_modalNeedsSync) {
		UpdateSeedModalUi(ctx);
	}
	if (g_modalOpened && g_titleDirty.exchange(false, std::memory_order_acq_rel)) {
		UpdateTitleDisplay(ctx);
	}

	bool showBar = false;
	if (!g_inGame.load(std::memory_order_acquire)) {
		if (g_charSelectPanel == D2RL::Widgets::InvalidHandle) {
			g_widgets->findPanel(ctx, "CharacterSelectPanel", &g_charSelectPanel);
		}
		if (g_charSelectPanel != D2RL::Widgets::InvalidHandle &&
		    D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
			D2RL::Widgets::State st {};
			if (g_widgets->getWidgetState(ctx, g_charSelectPanel, &st) == D2RL::Widgets::Result::Success) {
				showBar = st.visible;
			} else {
				g_charSelectPanel = D2RL::Widgets::InvalidHandle;
			}
		}
	}

	D2RL::Panels::PanelInfo barInfo {};
	barInfo.structSize = D2RL::Panels::PanelInfoSize;
	const bool haveBarInfo =
		g_panels->getPanelInfo(ctx, g_barHandle, &barInfo) == D2RL::Panels::Result::Success;
	const bool barIsOpen =
		haveBarInfo && barInfo.presentationState == D2RL::Panels::PresentationState::Open;

	if (showBar && !barIsOpen) {
		RefreshCharacters(true);
		RefreshAlwaysGenNewMapsState(ctx);
		if (haveBarInfo && barInfo.presentationState == D2RL::Panels::PresentationState::Unknown) {
			g_panels->closePanel(ctx, g_barHandle);
		}
		g_barWidget = D2RL::Widgets::InvalidHandle;
		if (g_panels->openPanel(ctx, g_barHandle) == D2RL::Panels::Result::Success) {
			g_barNeedsSync = true;
			UpdateSeedBarUi(ctx);
		}
	} else if (showBar && barIsOpen && g_barNeedsSync) {
		UpdateSeedBarUi(ctx);
	} else if (!showBar && (barIsOpen || !haveBarInfo || barInfo.presentationState != D2RL::Panels::PresentationState::Closed)) {
		g_panels->closePanel(ctx, g_barHandle);
		g_barWidget = D2RL::Widgets::InvalidHandle;
		g_barNeedsSync = false;
		g_controller.ResetState();
		if (g_modalOpened) {
			CloseSeedModal(ctx);
		}
	}

	if (showBar) {
		PollControllerOnUiThread(ctx);
	}
}

static void __cdecl OnOverlayFrame(const D2RL::PluginContext* ctx, const D2RL::Overlay::Frame* frame, void*) noexcept {
	if (ctx == nullptr || frame == nullptr || g_stopping.load(std::memory_order_acquire)) return;
	const uint64_t f = frame->frameNumber;
	const bool urgent = g_titleDirty.load(std::memory_order_acquire) ||
	                    g_resetHandles.load(std::memory_order_acquire) ||
	                    g_rescanSavesPending.load(std::memory_order_acquire) ||
	                    (g_toggleApplyStage != 0) ||
	                    g_syncToggleFromLoader;
	const uint64_t pollStep = (!g_inGame.load(std::memory_order_acquire) && g_cfgControllerEnabled && g_controller.IsAvailable()) ? 2 : 5;
	if ((urgent || f >= g_lastSyncFrame + pollStep) && g_threads != nullptr) {
		bool expected = false;
		if (g_uiSyncPending.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
			g_lastSyncFrame = f;
			if (g_threads->runOnUiThread(ctx, SyncMainMenuOnUiThread, nullptr) != D2RL::Threads::Result::Success) {
				g_uiSyncPending.store(false, std::memory_order_release);
			}
		}
	}
}

static void __cdecl OnGameplayEvent(const D2RL::PluginContext* ctx, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept {
	if (ctx == nullptr || !D2RL::Lifecycle::HasGameplayEventField(event, D2RL::Lifecycle::GameplayEventRequiredSize)) return;

	switch (event->kind) {
		case D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady:
			g_inGame.store(true, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			g_rescanSavesPending.store(true, std::memory_order_release);
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(ctx, SyncMainMenuOnUiThread, nullptr);
			}
			break;

		case D2RL::Lifecycle::GameplayEventKind::GameLeft:
			g_inGame.store(false, std::memory_order_release);
			g_resetHandles.store(true, std::memory_order_release);
			g_rescanSavesPending.store(true, std::memory_order_release);
			if (g_threads != nullptr) {
				g_threads->runOnUiThread(ctx, SyncMainMenuOnUiThread, nullptr);
			}
			break;

		default:
			break;
	}
}

static auto __cdecl OnUiMessage(const D2RL::PluginContext* ctx, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept -> D2RL::SharedEvents::UiMessageAction {
	if (ctx == nullptr || event == nullptr || event->target == nullptr || event->command == nullptr) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	const bool suppressMainMenu =
	    g_modalOpenAtomic.load(std::memory_order_acquire) ||
	    g_seedBarFocusSlot.load(std::memory_order_acquire) >= 0 ||
	    GetTickCount64() < g_suppressSettingsUntilMs.load(std::memory_order_acquire);
	if (suppressMainMenu &&
	    (std::strcmp(event->target, "CharacterSelect") == 0 ||
	     std::strcmp(event->target, "MainMenuHD") == 0)) {
		// Allow D2R's internal layout-reload / refresh messages through so M&K <-> Gamepad
		// switching re-initializes the Offline tab and character list cleanly.
		if (std::strcmp(event->command, "SelectTab") == 0 ||
		    std::strcmp(event->command, "CheckUpdateLinks") == 0 ||
		    std::strcmp(event->command, "UpdateCharacterInfo") == 0 ||
		    std::strcmp(event->command, "UpdateButtonLegend") == 0) {
			return D2RL::SharedEvents::UiMessageAction::Continue;
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (!g_allowInternalSettingsOpen.load(std::memory_order_acquire) &&
	    suppressMainMenu &&
	    std::strcmp(event->target, "PanelManager") == 0 &&
	    std::strcmp(event->command, "OpenPanel") == 0 &&
	    event->text != nullptr && std::strcmp(event->text, "D2RLoaderSettingsPanel") == 0) {
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (std::strcmp(event->target, "D2RLoaderSettingsPanelMessage") == 0) {
		if (std::strcmp(event->command, "SetAlwaysGenerateNewMaps") == 0 ||
		    std::strcmp(event->command, "SetKeepMapsPerDifficulty") == 0 ||
		    std::strcmp(event->command, "ApplyAndClose") == 0) {
			g_syncToggleFromLoader = true;
		}
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	if (std::strcmp(event->target, "OptionsPanelMessage") == 0) {
		if (std::strcmp(event->command, "AcceptChanges") == 0 ||
		    std::strcmp(event->command, "ResetToDefaults") == 0) {
			g_syncToggleFromLoader = true;
		}
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	if (std::strcmp(event->target, kEventTarget) != 0) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}

	const char* cmd = event->command;
	// Debounce D2R's ~1ms duplicate UI messages so buttons never double-step.
	const ULONGLONG nowTick = GetTickCount64();
	if (g_lastUiMsgCmd == cmd && (nowTick - g_lastUiMsgTick) < 30) {
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	g_lastUiMsgTick = nowTick;
	g_lastUiMsgCmd  = cmd;
	if (std::strcmp(cmd, "CharPrev") == 0) {
		if (!g_chars.empty()) {
			g_charIndex = (g_charIndex - 1 + static_cast<int>(g_chars.size())) % static_cast<int>(g_chars.size());
			g_editingSeed = 0;
			g_titleFocused = false;
			UpdateSeedBarUi(ctx);
			UpdateSeedModalUi(ctx);
		}
	} else if (std::strcmp(cmd, "CharNext") == 0) {
		if (!g_chars.empty()) {
			g_charIndex = (g_charIndex + 1) % static_cast<int>(g_chars.size());
			g_editingSeed = 0;
			g_titleFocused = false;
			UpdateSeedBarUi(ctx);
			UpdateSeedModalUi(ctx);
		}
	} else if (std::strcmp(cmd, "FocusTitle") == 0) {
		g_titleFocused = true;
		UpdateTitleDisplay(ctx);
	} else if (std::strcmp(cmd, "ToggleNewMaps") == 0) {
		RequestSetAlwaysGenNewMaps(ctx, !g_alwaysGenNewMaps);
	} else if (std::strcmp(cmd, "OpenModal") == 0) {
		g_titleFocused = false;
		OpenSeedModal(ctx, false);
	} else if (std::strcmp(cmd, "SaveFav") == 0) {
		g_titleFocused = false;
		PerformSaveFavorite(ctx);
	} else if (std::strcmp(cmd, "TabToggle") == 0) {
		g_showRecent = !g_showRecent;
		g_page = 0;
		g_editingSeed = 0;
		UpdateSeedModalUi(ctx);
	} else if (std::strcmp(cmd, "PagePrev") == 0) {
		if (g_page > 0) --g_page;
		UpdateSeedModalUi(ctx);
	} else if (std::strcmp(cmd, "PageNext") == 0) {
		++g_page;
		UpdateSeedModalUi(ctx);
	} else if (std::strncmp(cmd, "Use", 3) == 0 && cmd[3] >= '0' && cmd[3] < ('0' + kRowsPerPage)) {
		UseRowInModal(ctx, cmd[3] - '0');
	} else if (std::strncmp(cmd, "Edit", 4) == 0 && cmd[4] >= '0' && cmd[4] < ('0' + kRowsPerPage)) {
		const int idx = g_page * kRowsPerPage + (cmd[4] - '0');
		if (!g_showRecent && idx < static_cast<int>(g_lib.favorites.size())) {
			const auto& f = g_lib.favorites[static_cast<size_t>(idx)];
			g_editingSeed = f.seed;
			{
				std::lock_guard<std::mutex> lock(g_titleMutex);
				g_titleDraft = f.title;
			}
			UpdateSeedModalUi(ctx);
		} else if (g_showRecent && idx < static_cast<int>(g_lib.recent.size())) {
			const uint32_t s = g_lib.recent[static_cast<size_t>(idx)].seed;
			const auto* fav = g_lib.FindFavorite(s);
			g_editingSeed = s;
			{
				std::lock_guard<std::mutex> lock(g_titleMutex);
				g_titleDraft = fav ? fav->title : "";
			}
			UpdateSeedModalUi(ctx);
		}
	} else if (std::strncmp(cmd, "Del", 3) == 0 && cmd[3] >= '0' && cmd[3] < ('0' + kRowsPerPage)) {
		DelRowInModal(ctx, cmd[3] - '0');
	}

	return D2RL::SharedEvents::UiMessageAction::Consume;
}

static bool RegisterStaticResource(const D2RL::PluginContext* ctx, const char* path, const void* bytes, uint64_t byteCount) noexcept {
	const D2RL::Resources::ResourceRegistration reg {
		.structSize = D2RL::Resources::ResourceRegistrationSize,
		.flags      = 0,
		.path       = path,
		.bytes      = bytes,
		.byteCount  = byteCount,
	};
	D2RL::Resources::RegistrationHandle h = D2RL::Resources::InvalidHandle;
	return g_resources->registerResource(ctx, &reg, &h) == D2RL::Resources::Result::Success;
}

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &kPluginInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) return false;

	if (context->QueryService(&g_resources) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasResourceServiceField(g_resources, D2RL::ResourceServiceRequiredSize) ||
	    context->QueryService(&g_panels) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceRequiredSize) ||
	    context->QueryService(&g_widgets) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasWidgetServiceField(g_widgets, D2RL::WidgetServiceRequiredSize) ||
	    context->QueryService(&g_lifecycle) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasLifecycleServiceField(g_lifecycle, D2RL::LifecycleServiceRequiredSize) ||
	    context->QueryService(&g_shared) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasSharedEventServiceField(g_shared, D2RL::SharedEventServiceRequiredSize) ||
	    context->QueryService(&g_threads) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasThreadServiceField(g_threads, D2RL::ThreadServiceRequiredSize) ||
	    context->QueryService(&g_overlay) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRequiredSize) ||
	    context->QueryService(&g_input) != D2RL::ServiceQueryResult::Success ||
	    !D2RL::HasInputServiceField(g_input, D2RL::InputServiceRegisterKeyListenerFieldEnd)) {
		D2RL::LogError(context, "Map Seed Manager: required D2RLoader services unavailable.");
		return false;
	}

	LoadPluginConfig(context);
	if (g_cfgControllerEnabled) {
		g_controller.Init();
	}
	g_alwaysGenNewMaps      = SeedMgr::ReadAlwaysGenerateNewMapsFromToml(false);
	g_keepMapsPerDifficulty = SeedMgr::ReadKeepMapsPerDifficultyFromToml(false);
	if (g_keepMapsPerDifficulty) {
		D2RL::LogInfo(context, "Map Seed Manager: disabled because d2rloader.keep_maps_per_difficulty is enabled.");
	}
	g_lib.maxRecent = g_cfgMaxRecent;
	g_lib.Load();
	RefreshCharacters(false);
	for (const auto& c : g_chars) {
		if (g_lib.recent.size() < g_lib.maxRecent) {
			bool exists = false;
			for (const auto& r : g_lib.recent) {
				if (r.seed == c.seed) { exists = true; break; }
			}
			if (!exists) {
				g_lib.recent.push_back({ c.seed, c.name, c.difficulty });
			}
		}
	}
	g_lib.Save();

	if (!RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/modal-tall-bg.sprite", UiKitSprites::kModalBgHi, sizeof(UiKitSprites::kModalBgHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/modal-tall-bg.lowend.sprite", UiKitSprites::kModalBgLo, sizeof(UiKitSprites::kModalBgLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/input-box.sprite", UiKitSprites::kInputBoxHi, sizeof(UiKitSprites::kInputBoxHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/input-box.lowend.sprite", UiKitSprites::kInputBoxLo, sizeof(UiKitSprites::kInputBoxLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-action.sprite", UiKitSprites::kBtnActionHi, sizeof(UiKitSprites::kBtnActionHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-action.lowend.sprite", UiKitSprites::kBtnActionLo, sizeof(UiKitSprites::kBtnActionLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-prev-char.sprite", UiKitSprites::kBtnPrevCharHi, sizeof(UiKitSprites::kBtnPrevCharHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-prev-char.lowend.sprite", UiKitSprites::kBtnPrevCharLo, sizeof(UiKitSprites::kBtnPrevCharLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-next-char.sprite", UiKitSprites::kBtnNextCharHi, sizeof(UiKitSprites::kBtnNextCharHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-next-char.lowend.sprite", UiKitSprites::kBtnNextCharLo, sizeof(UiKitSprites::kBtnNextCharLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-row-gold.sprite", UiKitSprites::kBtnRowGoldHi, sizeof(UiKitSprites::kBtnRowGoldHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-row-gold.lowend.sprite", UiKitSprites::kBtnRowGoldLo, sizeof(UiKitSprites::kBtnRowGoldLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-row-slate.sprite", UiKitSprites::kBtnRowSlateHi, sizeof(UiKitSprites::kBtnRowSlateHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/btn-row-slate.lowend.sprite", UiKitSprites::kBtnRowSlateLo, sizeof(UiKitSprites::kBtnRowSlateLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/arrow-prev.sprite", UiKitSprites::kArrowPrevHi, sizeof(UiKitSprites::kArrowPrevHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/arrow-prev.lowend.sprite", UiKitSprites::kArrowPrevLo, sizeof(UiKitSprites::kArrowPrevLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/arrow-next.sprite", UiKitSprites::kArrowNextHi, sizeof(UiKitSprites::kArrowNextHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/arrow-next.lowend.sprite", UiKitSprites::kArrowNextLo, sizeof(UiKitSprites::kArrowNextLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/reroll-btn.sprite", BarButtonSprites::kRerollHi, sizeof(BarButtonSprites::kRerollHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/reroll-btn.lowend.sprite", BarButtonSprites::kRerollLo, sizeof(BarButtonSprites::kRerollLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/reroll-off-btn.sprite", BarButtonSprites::kRerollOffHi, sizeof(BarButtonSprites::kRerollOffHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/reroll-off-btn.lowend.sprite", BarButtonSprites::kRerollOffLo, sizeof(BarButtonSprites::kRerollOffLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/seeds-saved-btn.sprite", BarButtonSprites::kSeedsSavedHi, sizeof(BarButtonSprites::kSeedsSavedHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/seeds-saved-btn.lowend.sprite", BarButtonSprites::kSeedsSavedLo, sizeof(BarButtonSprites::kSeedsSavedLo)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/seeds-unsaved-btn.sprite", BarButtonSprites::kSeedsUnsavedHi, sizeof(BarButtonSprites::kSeedsUnsavedHi)) ||
	    !RegisterStaticResource(context, "data/hd/global/ui/d2rloader/map-seed-manager/seeds-unsaved-btn.lowend.sprite", BarButtonSprites::kSeedsUnsavedLo, sizeof(BarButtonSprites::kSeedsUnsavedLo)) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/map-seed-manager/SeedBarhd.json", kSeedBarLayoutJson, sizeof(kSeedBarLayoutJson) - 1) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/controller/map-seed-manager/SeedBarhd.json", kSeedBarLayoutJson, sizeof(kSeedBarLayoutJson) - 1) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/map-seed-manager/SeedModalhd.json", kSeedModalLayoutJson, sizeof(kSeedModalLayoutJson) - 1) ||
	    !RegisterStaticResource(context, "data/global/ui/layouts/controller/map-seed-manager/SeedModalhd.json", kSeedModalLayoutJson, sizeof(kSeedModalLayoutJson) - 1)) {
		D2RL::LogError(context, "Map Seed Manager: failed to register UI layouts.");
		return false;
	}

	const D2RL::Panels::PanelRegistration barReg {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::None,
		.localId    = kBarLocalId,
	};
	const D2RL::Panels::PanelRegistration modalReg {
		.structSize = D2RL::Panels::PanelRegistrationSize,
		.flags      = D2RL::Panels::PanelFlags::CloseOnEscape | D2RL::Panels::PanelFlags::TextEntry,
		.localId    = kModalLocalId,
	};
	if (g_panels->registerPanel(context, &barReg, &g_barHandle) != D2RL::Panels::Result::Success ||
	    g_panels->registerPanel(context, &modalReg, &g_modalHandle) != D2RL::Panels::Result::Success) {
		D2RL::LogError(context, "Map Seed Manager: failed to register panels.");
		return false;
	}

	const D2RL::SharedEvents::UiMessageListener uiListener {
		.structSize = D2RL::SharedEvents::UiMessageListenerSize,
		.flags      = 0,
		.priority   = 100,
		.reserved   = 0,
		.callback   = OnUiMessage,
		.userData   = nullptr,
	};
	D2RL::SharedEvents::ListenerHandle uiH = D2RL::SharedEvents::InvalidHandle;
	if (g_shared->registerUiMessageListener(context, &uiListener, &uiH) != D2RL::SharedEvents::Result::Success) {
		D2RL::LogError(context, "Map Seed Manager: failed to register UI message listener.");
		return false;
	}

	const D2RL::Input::KeyListenerRegistration keyReg {
		.structSize = D2RL::Input::KeyListenerRegistrationSize,
		.flags      = 0,
		.callback   = OnKeyEvent,
		.userData   = nullptr,
	};
	D2RL::Input::KeyListenerHandle keyH = D2RL::Input::InvalidKeyListenerHandle;
	if (g_input->registerKeyListener(context, &keyReg, &keyH) != D2RL::Input::Result::Success) {
		D2RL::LogError(context, "Map Seed Manager: failed to register key listener.");
		return false;
	}

	for (auto kind : { D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady, D2RL::Lifecycle::GameplayEventKind::GameLeft }) {
		const D2RL::Lifecycle::GameplayEventListener listener {
			.structSize = D2RL::Lifecycle::GameplayEventListenerSize,
			.flags      = 0,
			.kind       = kind,
			.reserved   = 0,
			.callback   = OnGameplayEvent,
			.userData   = nullptr,
		};
		D2RL::Lifecycle::ListenerHandle h = D2RL::Lifecycle::InvalidHandle;
		if (g_lifecycle->registerGameplayEventListener(context, &listener, &h) != D2RL::Lifecycle::Result::Success) {
			D2RL::LogError(context, "Map Seed Manager: failed to register gameplay lifecycle listener.");
			return false;
		}
	}

	const D2RL::Overlay::CallbackRegistration overlayReg {
		.structSize = D2RL::Overlay::CallbackRegistrationSize,
		.flags      = 0,
		.phase      = D2RL::Overlay::Phase::AfterGameUi,
		.priority   = 0,
		.callback   = OnOverlayFrame,
		.userData   = nullptr,
	};
	D2RL::Overlay::CallbackHandle overlayH = D2RL::Overlay::InvalidCallbackHandle;
	if (g_overlay->registerFrameCallback(context, &overlayReg, &overlayH) != D2RL::Overlay::Result::Success) {
		D2RL::LogError(context, "Map Seed Manager: failed to register overlay frame callback.");
		return false;
	}

	if (D2RL::HasOverlayServiceField(g_overlay, D2RL::OverlayServiceRegisterFrameListenerFieldEnd) &&
	    g_overlay->registerFrameListener) {
		D2RL::Overlay::FrameListenerRegistration flr {};
		flr.structSize = D2RL::Overlay::FrameListenerRegistrationSize;
		flr.phase      = D2RL::Overlay::Phase::AfterGameUi;
		flr.callback   = [](const D2RL::PluginContext* cbCtx, const D2RL::Overlay::Frame* frame, void*) noexcept -> D2RL::Overlay::FrameResult {
			if (!g_stopping.load(std::memory_order_acquire)) {
				g_ctrlTooltip.Draw(cbCtx, g_overlay, frame);
			}
			return D2RL::Overlay::FrameResult::Drawn;
		};
		(void)g_overlay->registerFrameListener(context, &flr, &g_tooltipLsn);
	}

	g_stopping.store(false, std::memory_order_release);
	D2RL::LogInfoF(context, "Map Seed Manager %s loaded (%zu offline characters, %zu favorites, %zu recent).",
		kPluginInfo.version, g_chars.size(), g_lib.favorites.size(), g_lib.recent.size());
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_stopping.store(true, std::memory_order_release);
	g_inGame.store(false, std::memory_order_release);
	g_modalOpenAtomic.store(false, std::memory_order_release);
}
