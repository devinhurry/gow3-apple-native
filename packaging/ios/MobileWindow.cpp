// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed game output. UIKit owns the actual drawable, input and system dialogs.
#include "gow3_overlay.h"
#include "sdl_window.h"
#include <cstdio>
#include <atomic>
#include <utility>

extern "C" void g3_show_dialog(const char* title, const char* text, const char* const* items,
                                unsigned count, int focus);
namespace {
std::atomic<int> result{-2};
std::string entered;
std::mutex lock;
}

extern "C" void g3_dialog_finish(int choice, const char* text) {
    std::lock_guard guard{lock};
    entered = text ? text : "";
    result = choice;
}

namespace Frontend {
WindowSDL::WindowSDL(s32 w, s32 h, const char*) : width(w), height(h) {}
WindowSDL::~WindowSDL() = default;
void WindowSDL::BeginTextInput(const std::string& value, const std::string& prompt) {
    result = -1;
    g3_show_dialog(prompt.c_str(),value.c_str(),nullptr,0,0);
}
int WindowSDL::PollTextInput(std::string& value) {
    std::lock_guard guard{lock};
    if (result == -1) return 0;
    if (result < 0) return 2;
    value = entered;
    return 1;
}
}

namespace Gow3Overlay {
void BeginChoice(const std::string& title, const std::vector<std::string>& items,
                 std::vector<Gow3Png::Image>, int focus) {
    std::vector<const char*> names;
    for (const auto& name : items) names.push_back(name.c_str());
    result = -1;
    g3_show_dialog(title.c_str(),nullptr,names.data(),names.size(),focus);
}
int PollChoice() { return result.load(); }
bool CapturesInput() { return result == -1; }
void ShowNotice(const std::string& text, int) { std::fprintf(stderr,"GOW3: %s\n",text.c_str()); }
void SetLoading(bool active,u32 done,u32 total) {
    if (active && (!done || done == total)) std::printf("Preparing pipelines %u/%u\n",done,total);
}
// The desktop settings overlay and its telemetry are not drawn over UIKit.
void Init(const Vulkan::Instance&, vk::Format, u32) {}
bool Visible() { return false; }
void Render(vk::CommandBuffer,vk::ImageView,vk::Extent2D) {}
void SetFrameGenerationRates(float,float,unsigned,unsigned) {}
void SetDisplayInfo(int,int,int,int,bool) {}
void SetBackgroundLoading(u32,u32) {}
}
