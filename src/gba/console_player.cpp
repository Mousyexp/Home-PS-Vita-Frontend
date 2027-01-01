// Dispatch one active console through the common Home player.
#include <libretro.h>
#define HOME_CONSOLE_PLAYER
#define CORE_API(F) F(retro_deinit) \
    F(retro_get_memory_data) \
    F(retro_get_memory_size) \
    F(retro_get_system_av_info) \
    F(retro_get_system_info) \
    F(retro_init) \
    F(retro_load_game) \
    F(retro_reset) \
    F(retro_run) \
    F(retro_serialize) \
    F(retro_serialize_size) \
    F(retro_set_audio_sample) \
    F(retro_set_audio_sample_batch) \
    F(retro_set_controller_port_device) \
    F(retro_set_environment) \
    F(retro_set_input_poll) \
    F(retro_set_input_state) \
    F(retro_set_video_refresh) \
    F(retro_unload_game) \
    F(retro_unserialize)
#define DECLARE(n) extern "C" decltype(n) nes_##n, snes_##n, md_##n;
CORE_API(DECLARE)
#undef DECLARE
namespace cocoon::console {
struct Functions {
#define SLOT(n) decltype(&::n) n;
CORE_API(SLOT)
#undef SLOT
};
#define NES(n) &nes_##n,
#define SNES(n) &snes_##n,
#define MD(n) &md_##n,
static const Functions nesCore={CORE_API(NES)},snesCore={CORE_API(SNES)},mdCore={CORE_API(MD)};
static const Functions* core=nullptr;
#undef NES
#undef SNES
#undef MD
}
#define retro_deinit core->retro_deinit
#define retro_get_memory_data core->retro_get_memory_data
#define retro_get_memory_size core->retro_get_memory_size
#define retro_get_system_av_info core->retro_get_system_av_info
#define retro_get_system_info core->retro_get_system_info
#define retro_init core->retro_init
#define retro_load_game core->retro_load_game
#define retro_reset core->retro_reset
#define retro_run core->retro_run
#define retro_serialize core->retro_serialize
#define retro_serialize_size core->retro_serialize_size
#define retro_set_audio_sample core->retro_set_audio_sample
#define retro_set_audio_sample_batch core->retro_set_audio_sample_batch
#define retro_set_controller_port_device core->retro_set_controller_port_device
#define retro_set_environment core->retro_set_environment
#define retro_set_input_poll core->retro_set_input_poll
#define retro_set_input_state core->retro_set_input_state
#define retro_set_video_refresh core->retro_set_video_refresh
#define retro_unload_game core->retro_unload_game
#define retro_unserialize core->retro_unserialize
#include "player.cpp"
