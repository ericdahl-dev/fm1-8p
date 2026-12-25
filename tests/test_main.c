/*
 * Test entry point. The test files are included directly so they share
 * one tinytest instance (a unity build keeps the runner single-header).
 */
#include <string.h>

#include "tinytest.h"
#include "analysis.h"

/* The public header gives callers the engine's storage, not the chorus
 * functions: fm_chorus_* is internal (engine/chorus.h). */
#include "../engine/fm1_8p.h"
#ifdef FM_CHORUS_H
#error "fm1_8p.h must not include engine/chorus.h"
#endif

/* The filter a sample at a time, which the engine no longer has: the tests' reference. */
#include "filter_sample.c"

#include "test_engine.c"
#include "test_host.c"
#include "test_poly.c"
#include "test_last_voice.c"
#include "test_steal.c"
#include "test_env_carry.c"
#include "test_env_gain.c"
#include "test_load_filter.c"
#include "test_load_glide.c"
#include "test_unison.c"
#include "test_cpu_test.c"
#include "test_bench.c"
#include "test_osc.c"
#include "test_chorus.c"
#include "test_lfo.c"
#include "test_mod.c"
#include "test_lfo_delay.c"
#include "test_wheel.c"
#include "test_vcf_lfo.c"
#include "test_mod_dest.c"
#include "test_filter.c"
#include "test_busy.c"
#include "test_voice_life.c"
#include "test_vfilter.c"
#include "test_filter_oracle.c"
#include "test_play.c"
#include "test_headroom.c"
#include "test_ui.c"
#include "test_patches.c"
#include "test_units.c"
#include "test_dyna.c"
#include "test_glide.c"
#include "test_patch_store.c"
#include "test_patch_vectors.c"
#include "test_pattern_store.c"
#include "test_ui_save.c"
#include "test_ui_seq.c"
#include "test_settings_store.c"
#include "test_ui_reach.c"
#include "test_seq.c"
#include "test_seq_play.c"
#include "test_seq_clock.c"
#include "test_seq_meter.c"
#include "test_play_patterns.c"
#include "test_pattern_now.c"
#include "test_svf.c"
#include "test_porta.c"
#include "test_dfont.c"
#include "test_skyline.c"
#include "test_ui_boot.c"
#include "test_ui_format.c"
#include "test_source_lp.c"
#include "test_sync_start.c"
#include "test_render_add.c"
#include "test_vcf_top.c"
#include "test_res_top.c"
#include "test_jx8p.c"
#include "test_syx_import.c"
#include "test_slot_bank.c"
#include "test_patch_now.c"
#include "test_text.c"

int main(void)
{
    run_engine_tests();
    run_host_tests();
    run_poly_tests();
    run_last_voice_tests();
    run_steal_tests();
    run_sync_start_tests();
    run_render_add_tests();
    run_env_carry_tests();
    run_env_gain_tests();
    run_load_filter_tests();
    run_load_glide_tests();
    run_unison_tests();
    run_cpu_test_tests();
    run_bench_tests();
    run_osc_tests();
    run_chorus_tests();
    run_lfo_tests();
    run_mod_tests();
    run_lfo_delay_tests();
    run_wheel_tests();
    run_vcf_lfo_tests();
    run_mod_dest_tests();
    run_filter_tests();
    run_busy_tests();
    run_voice_life_tests();
    run_vfilter_tests();
    run_filter_oracle_tests();
    run_play_tests();
    run_headroom_tests();
    run_ui_tests();
    run_patches_tests();
    run_units_tests();
    run_dyna_tests();
    run_glide_tests();
    run_patch_store_tests();
    run_patch_vectors_tests();
    run_pattern_store_tests();
    run_ui_save_tests();
    run_ui_seq_tests();
    run_settings_store_tests();
    run_ui_reach_tests();
    run_seq_tests();
    run_seq_play_tests();
    run_seq_clock_tests();
    run_seq_meter_tests();
    run_play_patterns_tests();
    run_pattern_now_tests();
    run_patch_now_tests();
    run_text_tests();
    run_svf_tests();
    run_porta_tests();
    run_dfont_tests();
    run_skyline_tests();
    run_ui_boot_tests();
    run_ui_format_tests();
    run_source_lp_tests();
    run_vcf_top_tests();
    run_res_top_tests();
    run_jx8p_tests();
    run_syx_import_tests();
    run_slot_bank_tests();
    return tt_report();
}
