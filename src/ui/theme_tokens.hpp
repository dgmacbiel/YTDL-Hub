#pragma once

#include <bamboo/bamboo.hpp>

namespace ytdl::ui::palette {

// Paleta Dark Slate + Emerald alinhada ao Conceito 3 (Hub de Mídia)
constexpr bamboo::Color kBgApp         = bamboo::rgb(0x0D1117);
constexpr bamboo::Color kBgSidebar     = bamboo::rgb(0x111722);
constexpr bamboo::Color kBgSurface     = bamboo::rgb(0x161E2B);
constexpr bamboo::Color kBgSurfaceAlt  = bamboo::rgb(0x1C2636);
constexpr bamboo::Color kBgInput       = bamboo::rgb(0x0F1520);
constexpr bamboo::Color kBgConsole     = bamboo::rgb(0x0A0E14);

constexpr bamboo::Color kBorder        = bamboo::rgb(0x253247);
constexpr bamboo::Color kBorderStrong  = bamboo::rgb(0x334663);

constexpr bamboo::Color kFgPrimary     = bamboo::rgb(0xF1F5F9);
constexpr bamboo::Color kFgSecondary   = bamboo::rgb(0x94A3B8);
constexpr bamboo::Color kFgMuted       = bamboo::rgb(0x64748B);

constexpr bamboo::Color kEmerald       = bamboo::rgb(0x10B981);
constexpr bamboo::Color kEmeraldDim    = bamboo::rgba(0x10B981, 38);
constexpr bamboo::Color kEmeraldBorder = bamboo::rgba(0x10B981, 110);

constexpr bamboo::Color kSky           = bamboo::rgb(0x38BDF8);
constexpr bamboo::Color kSkyDim        = bamboo::rgba(0x38BDF8, 34);

constexpr bamboo::Color kAmber         = bamboo::rgb(0xF59E0B);
constexpr bamboo::Color kAmberDim      = bamboo::rgba(0xF59E0B, 38);

constexpr bamboo::Color kRed           = bamboo::rgb(0xEF4444);
constexpr bamboo::Color kRedDim        = bamboo::rgba(0xEF4444, 38);

constexpr bamboo::Color kBackdrop      = bamboo::rgba(0x05080F, 185);

inline bamboo::Theme make_theme() {
    bamboo::Theme t = bamboo::Theme::dark();
    t.bg = kBgApp;
    t.surface = kBgSurface;
    t.surface_alt = kBgSurfaceAlt;
    t.fg = kFgPrimary;
    t.fg_muted = kFgSecondary;
    t.border = kBorder;
    t.primary = kEmerald;
    t.primary_fg = bamboo::rgb(0x04130D);
    t.success = kEmerald;
    t.danger = kRed;
    t.radius_sm = 6.0f;
    t.radius_md = 10.0f;
    t.radius_lg = 14.0f;
    t.radius_panel = 12.0f;
    t.radius_input = 8.0f;
    return t;
}

} // namespace ytdl::ui::palette
