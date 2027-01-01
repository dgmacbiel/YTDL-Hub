#pragma once

#include "ui/app_state.hpp"
#include <bamboo/bamboo.hpp>

namespace ytdl::ui {

bamboo::Element build_modal_overlay(bamboo::Ui& ui, AppState& state);

} // namespace ytdl::ui
