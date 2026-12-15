# Original addresses → C++

392 original entry points · 448 linked C++ functions · 649 links

Search for a virtual address in this page, then follow the link to the corresponding C++ definition. Several functions can share an entry point. A **Site** link identifies a related operation within a larger routine. It may lead to a caller or a helper.

[How to read the evidence](research.md) · [Look up a C++ function](engine-to-original.md)

## 0x41xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x41af50` | [`orig_41af50_cai_defaults · mission`](../src/assets/mission.cpp#L175) | Name |
| `0x41b250` | [`orig_41b250_activate_ai · orig_ai`](../src/game/orig_ai.cpp#L594) | Name |
| `0x41b610` | [`orig_41b610_do_ai · orig_ai`](../src/game/orig_ai.cpp#L3790) | Name |
| `0x41b850` | [`orig_41b850_can_build_unit · orig_ai`](../src/game/orig_ai.cpp#L919) | Name |
| `0x41b910` | [`orig_41b910_find_best_unit · orig_ai`](../src/game/orig_ai.cpp#L959) | Name |
| `0x41b910` | [`orig_41b910_score · orig_ai`](../src/game/orig_ai.cpp#L936) | Name |
| `0x41bbb0` | [`get_best_building · orig_ai`](../src/game/orig_ai.cpp#L2526) | Site |
| `0x41bdb0` | [`orig_41bdb0_get_best_unit · orig_ai`](../src/game/orig_ai.cpp#L1725) | Name |
| `0x41bea0` | [`orig_41bea0_should_build_now · orig_ai`](../src/game/orig_ai.cpp#L887) | Name |
| `0x41bf00` | [`orig_41bf00_do_repairs · orig_ai`](../src/game/orig_ai.cpp#L824) | Name |
| `0x41bfe0` | [`orig_41bfe0_do_build_units · orig_ai`](../src/game/orig_ai.cpp#L1015) | Name |
| `0x41c070` | [`orig_41c070_do_protection · orig_ai`](../src/game/orig_ai.cpp#L3440) | Name |
| `0x41c270` | [`orig_41c270_do_defence · orig_ai`](../src/game/orig_ai.cpp#L3488) | Name |
| `0x41c340` | [`orig_41c340_group_strength · orig_ai`](../src/game/orig_ai.cpp#L1940) | Name |
| `0x41c3e0` | [`orig_41c3e0_group_new_units · orig_ai`](../src/game/orig_ai.cpp#L2319) | Name |
| `0x41c3e0` | [`get_selected · orig_ai`](../src/game/orig_ai.cpp#L499) | Site |
| `0x41c3e0` | [`orig_41b250_activate_ai · orig_ai`](../src/game/orig_ai.cpp#L594) | Site |
| `0x41c3e0` | [`reset_selected · orig_ai`](../src/game/orig_ai.cpp#L512) | Site |
| `0x41c920` | [`orig_41c920_do_attack_buildings · orig_ai`](../src/game/orig_ai.cpp#L3392) | Name |
| `0x41c920` | [`orig_41c920_timer · orig_ai`](../src/game/orig_ai.cpp#L3384) | Name |
| `0x41ca60` | [`orig_41ca60_splinter · orig_ai`](../src/game/orig_ai.cpp#L1948) | Name |
| `0x41ca60` | [`orig_41b250_activate_ai · orig_ai`](../src/game/orig_ai.cpp#L594) | Site |
| `0x41ca60` | [`orig_41c070_do_protection · orig_ai`](../src/game/orig_ai.cpp#L3440) | Site |
| `0x41ca60` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Site |
| `0x41ca60` | [`orig_4214a0_do_defend_checks · orig_ai`](../src/game/orig_ai.cpp#L3510) | Site |
| `0x41cb70` | [`orig_41cb70_unit_strength · orig_ai`](../src/game/orig_ai.cpp#L1929) | Name |
| `0x41cce0` | [`selected_group · orig_ai`](../src/game/orig_ai.cpp#L1912) | Site |
| `0x41cd50` | [`select_unit · orig_ai`](../src/game/orig_ai.cpp#L1904) | Site |
| `0x41cdb0` | [`clear_units · orig_ai`](../src/game/orig_ai.cpp#L383) | Site |
| `0x41cdb0` | [`get_selected · orig_ai`](../src/game/orig_ai.cpp#L499) | Site |
| `0x41cdb0` | [`reset_selected · orig_ai`](../src/game/orig_ai.cpp#L512) | Site |
| `0x41cdf0` | [`orig_41cdf0_best_side_to_attack · orig_ai`](../src/game/orig_ai.cpp#L2955) | Name |
| `0x41cdf0` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Site |
| `0x41ce50` | [`orig_41ce50_recalc_side_to_attack · orig_ai`](../src/game/orig_ai.cpp#L2911) | Name |
| `0x41d070` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Name |
| `0x41d070` | [`get_selected · orig_ai`](../src/game/orig_ai.cpp#L499) | Site |
| `0x41d070` | [`reset_selected · orig_ai`](../src/game/orig_ai.cpp#L512) | Site |
| `0x41d070` | [`task_0f · orig_ai`](../src/game/orig_ai.cpp#L2990) | Site |
| `0x41d070` | [`to_task_e · orig_ai`](../src/game/orig_ai.cpp#L2978) | Site |
| `0x41e180` | [`best_base_position · orig_ai`](../src/game/orig_ai.cpp#L2100) | Site |
| `0x41e180` | [`commence · orig_ai`](../src/game/orig_ai.cpp#L2200) | Site |
| `0x41e340` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Site |
| `0x41e340` | [`return_to_base · orig_ai`](../src/game/orig_ai.cpp#L2186) | Site |
| `0x41e3c0` | [`commence · orig_ai`](../src/game/orig_ai.cpp#L2200) | Site |
| `0x41e3c0` | [`send_group_to_point · orig_ai`](../src/game/orig_ai.cpp#L2121) | Site |
| `0x41e420` | [`orig_41e420_morale_check · orig_ai`](../src/game/orig_ai.cpp#L3373) | Name |
| `0x41e650` | [`orig_41e650_do_repair_units · orig_ai`](../src/game/orig_ai.cpp#L3560) | Name |
| `0x41e716` | [`orig_41e650_do_repair_units · orig_ai`](../src/game/orig_ai.cpp#L3560) | Site |
| `0x41e920` | [`orig_41e920_initial_buildings · orig_ai`](../src/game/orig_ai.cpp#L567) | Name |
| `0x41eab0` | [`orig_41eab0_monitor_buildings · orig_ai`](../src/game/orig_ai.cpp#L1101) | Name |
| `0x41ebc0` | [`orig_41ebc0_rebuild · orig_ai`](../src/game/orig_ai.cpp#L1520) | Name |
| `0x41ef30` | [`place_ready · orig_ai`](../src/game/orig_ai.cpp#L1421) | Port log |
| `0x41f560` | [`orig_41ebc0_rebuild · orig_ai`](../src/game/orig_ai.cpp#L1520) | Site |
| `0x41f5c0` | [`give_up_if_idle · orig_ai`](../src/game/orig_ai.cpp#L1497) | Site |
| `0x41f670` | [`orig_41f670_stop_start · orig_ai`](../src/game/orig_ai.cpp#L2769) | Name |
| `0x41fc80` | [`commence · orig_ai`](../src/game/orig_ai.cpp#L2200) | Site |
| `0x41fea0` | [`set_group_to_guard · orig_ai`](../src/game/orig_ai.cpp#L2130) | Site |
| `0x41fee0` | [`attack_best_building · orig_ai`](../src/game/orig_ai.cpp#L2567) | Site |
| `0x41fee0` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Site |

## 0x42xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x420010` | [`attack_object · orig_ai`](../src/game/orig_ai.cpp#L2727) | Site |
| `0x420350` | [`orig_420350_should_build_unit · orig_ai`](../src/game/orig_ai.cpp#L927) | Name |
| `0x4203d0` | [`orig_4203d0_build_carryalls · orig_ai`](../src/game/orig_ai.cpp#L1137) | Name |
| `0x420480` | [`orig_420480_find_group_for_delivery · orig_ai`](../src/game/orig_ai.cpp#L2280) | Name |
| `0x420480` | [`find_group_for_delivery · orig_ai`](../src/game/orig_ai.cpp#L2259) | Site |
| `0x420500` | [`orig_420500_do_attack_approachers · orig_ai`](../src/game/orig_ai.cpp#L3417) | Name |
| `0x420700` | [`commence · orig_ai`](../src/game/orig_ai.cpp#L2200) | Site |
| `0x420970` | [`attack_best_unit · orig_ai`](../src/game/orig_ai.cpp#L2600) | Site |
| `0x420970` | [`orig_41d070_monitor_groups · orig_ai`](../src/game/orig_ai.cpp#L3113) | Site |
| `0x420b20` | [`enemy_base_waypoint · orig_ai`](../src/game/orig_ai.cpp#L2619) | Site |
| `0x420c85` | [`do_unit_facings · orig_ai`](../src/game/orig_ai.cpp#L2297) | Site |
| `0x420e90` | [`find_random_position · orig_ai`](../src/game/orig_ai.cpp#L1280) | Site |
| `0x421000` | [`orig_421000_can_place_building · orig_ai`](../src/game/orig_ai.cpp#L1234) | Name |
| `0x4214a0` | [`orig_4214a0_do_defend_checks · orig_ai`](../src/game/orig_ai.cpp#L3510) | Name |
| `0x421710` | [`merge_groups · orig_ai`](../src/game/orig_ai.cpp#L2029) | Site |
| `0x421800` | [`orig_421800_dist2 · orig_air`](../src/game/orig_air.cpp#L202) | Name |
| `0x421c40` | [`orig_421c40_upgrade · orig_ai`](../src/game/orig_ai.cpp#L1611) | Name |
| `0x421cf0` | [`orig_421cf0_starport · orig_ai`](../src/game/orig_ai.cpp#L1650) | Name |
| `0x421e50` | [`orig_421e50_should_buy · orig_ai`](../src/game/orig_ai.cpp#L1629) | Name |
| `0x421fa0` | [`orig_421fa0_monitor_harvesters · orig_ai`](../src/game/orig_ai.cpp#L846) | Name |
| `0x421fa0` | [`get_selected · orig_ai`](../src/game/orig_ai.cpp#L499) | Site |
| `0x421fa0` | [`reset_selected · orig_ai`](../src/game/orig_ai.cpp#L512) | Site |
| `0x422140` | [`orig_422140_do_mcvs · orig_ai`](../src/game/orig_ai.cpp#L804) | Name |
| `0x422270` | [`orig_422270_do_special_weapons · orig_ai`](../src/game/orig_ai.cpp#L3653) | Name |
| `0x422800` | [`get_best_target · orig_ai`](../src/game/orig_ai.cpp#L3629) | Site |
| `0x422900` | [`orig_41c3e0_group_new_units · orig_ai`](../src/game/orig_ai.cpp#L2319) | Site |
| `0x422a80` | [`orig_41c3e0_group_new_units · orig_ai`](../src/game/orig_ai.cpp#L2319) | Site |
| `0x422c20` | [`orig_422c20_do_overrides · orig_ai`](../src/game/orig_ai.cpp#L1027) | Name |
| `0x422ec0` | [`orig_422ec0_deal_with_mcv · orig_ai`](../src/game/orig_ai.cpp#L772) | Name |
| `0x423020` | [`orig_423020_can_deploy_mcv_here · orig_ai`](../src/game/orig_ai.cpp#L705) | Name |
| `0x423100` | [`orig_423100_kick · orig_ai`](../src/game/orig_ai.cpp#L751) | Name |
| `0x423220` | [`orig_423220_place_to_move · orig_ai`](../src/game/orig_ai.cpp#L719) | Name |
| `0x423440` | [`send_some_to_attack_bldg · orig_ai`](../src/game/orig_ai.cpp#L2666) | Site |
| `0x4235e0` | [`orig_4235e0_take_over · orig_ai`](../src/game/orig_ai.cpp#L3749) | Name |
| `0x4237a0` | [`check_target · orig_ai`](../src/game/orig_ai.cpp#L1998) | Site |
| `0x423c50` | [`orig_423c50_drag_box · orig_render`](../src/game/orig_render.cpp#L836) | Name |
| `0x423d20` | [`orig_423d20_terrain · orig_render`](../src/game/orig_render.cpp#L799) | Name |
| `0x423fb0` | [`orig_423fb0_shroud · orig_render`](../src/game/orig_render.cpp#L691) | Name |
| `0x426000` | [`orig_426000_radar · orig_render`](../src/game/orig_render.cpp#L842) | Name |
| `0x427d50` | [`orig_427d50_foundations · orig_render`](../src/game/orig_render.cpp#L250) | Name |
| `0x428070` | [`orig_428070_bullets · orig_render`](../src/game/orig_render.cpp#L632) | Name |
| `0x428220` | [`orig_428220_puffs · orig_render`](../src/game/orig_render.cpp#L675) | Name |
| `0x4282f0` | [`orig_4282f0_explosions · orig_render`](../src/game/orig_render.cpp#L331) | Name |
| `0x428ca0` | [`orig_428ca0_battlefield · orig_render`](../src/game/orig_render.cpp#L826) | Name |
| `0x428e30` | [`orig_428e30_objects · orig_render`](../src/game/orig_render.cpp#L439) | Name |
| `0x42a5d0` | [`orig_42a5d0_air · orig_render`](../src/game/orig_render.cpp#L373) | Name |
| `0x42af00` | [`orig_42af00_ground_infantry · orig_render`](../src/game/orig_render.cpp#L287) | Name |
| `0x42b590` | [`orig_42b590_log · orig_path`](../src/game/orig_path.cpp#L17) | Name |

## 0x43xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x43dcb0` | [`orig_43dcb0_mp_scores · ui_screens`](../src/game/ui_screens.cpp#L2392) | Name |

## 0x44xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x442a00` | [`orig_442a00_unit_speed · orig_production`](../src/game/orig_production.cpp#L85) | Name |
| `0x442b10` | [`orig_442b10_bldg_speed · orig_production`](../src/game/orig_production.cpp#L74) | Name |
| `0x442c20` | [`orig_442c20_exit_free · orig_ai`](../src/game/orig_ai.cpp#L1009) | Name |
| `0x442c20` | [`orig_442c20_build_pos · orig_production`](../src/game/orig_production.cpp#L196) | Name |
| `0x4430d0` | [`orig_4430d0_can_unit_be_built · orig_ai`](../src/game/orig_ai.cpp#L897) | Name |
| `0x4431d0` | [`orig_4431d0_can_upgrade · orig_production`](../src/game/orig_production.cpp#L160) | Name |
| `0x443250` | [`GameWorld::can_deploy_mcv · world`](../src/game/world.cpp#L2249) | Source note |
| `0x446690` | [`GameWorld::step · world`](../src/game/world.cpp#L2975) | Site |
| `0x4466e0` | [`orig_4466e0_special_picks · orig_production`](../src/game/orig_production.cpp#L251) | Name |
| `0x4467e0` | [`orig_4467e0_do_icon_build · orig_production`](../src/game/orig_production.cpp#L296) | Name |
| `0x446b6c` | [`orig_4467e0_do_icon_build · orig_production`](../src/game/orig_production.cpp#L296) | Site |
| `0x44a9f0` | [`orig_44a9f0_do_repairs · orig_building`](../src/game/orig_building.cpp#L909) | Name |
| `0x44a9f0` | [`GameWorld::step · world`](../src/game/world.cpp#L2975) | Site |
| `0x44abe0` | [`GameWorld::update_spice_storage · world`](../src/game/world.cpp#L2101) | Port log |
| `0x44aca0` | [`GameWorld::step · world`](../src/game/world.cpp#L2975) | Source note |
| `0x44b170` | [`orig_44b170_assign_team · orig_input`](../src/game/orig_input.cpp#L351) | Name |
| `0x44b1d0` | [`orig_49b7f0_update_building · orig_building`](../src/game/orig_building.cpp#L601) | Site |
| `0x44b1f0` | [`orig_44b1f0_set_primary · orig_building`](../src/game/orig_building.cpp#L144) | Name |
| `0x44c4f0` | [`GameWorld::step · world`](../src/game/world.cpp#L2975) | Site |
| `0x44c842` | [`orig_44c842_load_word · orig_map`](../src/game/orig_map.cpp#L70) | Name |
| `0x44cff0` | [`GameWorld::orig_44cff0_reveal_units · world`](../src/game/world.cpp#L1126) | Name |
| `0x44d500` | [`orig_44d500_thumper · orig_air`](../src/game/orig_air.cpp#L1666) | Name |
| `0x44d630` | [`orig_44d630_unit · orig_air`](../src/game/orig_air.cpp#L1689) | Name |
| `0x44d760` | [`orig_44d760_find_spice · orig_states`](../src/game/orig_states.cpp#L189) | Name |
| `0x44d970` | [`orig_44d970_thick_neighbour · orig_states`](../src/game/orig_states.cpp#L167) | Name |
| `0x44da90` | [`orig_44da90_free_infantry_slot · orig_path`](../src/game/orig_path.cpp#L45) | Name |
| `0x44dac0` | [`orig_44dac0_concrete_count · orig_events`](../src/game/orig_events.cpp#L607) | Name |
| `0x44dac0` | [`GameWorld::clear_damage_44dac0 · world`](../src/game/world.cpp#L82) | Site |
| `0x44dac0` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Site |
| `0x44dac0` | [`GameWorld::load_multiplayer · world`](../src/game/world.cpp#L781) | Site |
| `0x44dac0` | [`GameWorld::load_skirmish · world`](../src/game/world.cpp#L494) | Site |
| `0x44dbd0` | [`orig_44dbd0_take_over_units · orig_building`](../src/game/orig_building.cpp#L214) | Name |
| `0x44dbd0` | [`orig_44dbd0_place_building · orig_map`](../src/game/orig_map.cpp#L136) | Name |
| `0x44df60` | [`orig_44df60_remove_building · orig_map`](../src/game/orig_map.cpp#L176) | Name |
| `0x44dfde` | [`orig_44df60_remove_building · orig_map`](../src/game/orig_map.cpp#L176) | Site |
| `0x44e084` | [`orig_44df60_remove_building · orig_map`](../src/game/orig_map.cpp#L176) | Site |
| `0x44e4d0` | [`orig_44e4d0_has_spice · orig_map`](../src/game/orig_map.cpp#L271) | Name |
| `0x44e580` | [`orig_44e580_frame_of_mask · orig_render`](../src/game/orig_render.cpp#L716) | Name |
| `0x44e580` | [`orig_44e580_wall_frame · orig_render`](../src/game/orig_render.cpp#L721) | Name |
| `0x44e6d0` | [`update_wall_frames_44e6d0 · orig_map`](../src/game/orig_map.cpp#L492) | Site |
| `0x44e800` | [`GameWorld::step_crates_and_blooms · world`](../src/game/world.cpp#L4513) | Site |
| `0x44ef10` | [`orig_44ef10_bloom · orig_events`](../src/game/orig_events.cpp#L2532) | Name |
| `0x44f110` | [`GameWorld::bloom_respawn · world`](../src/game/world.cpp#L4496) | Site |
| `0x44f1b0` | [`MissionState::add_building_skirt · mission`](../src/assets/mission.cpp#L356) | Site |
| `0x44f2f0` | [`orig_44f2f0_remove_skirt · orig_building`](../src/game/orig_building.cpp#L743) | Name |
| `0x44f770` | [`orig_44f770_init_side_checks · orig_events`](../src/game/orig_events.cpp#L1543) | Name |

## 0x45xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x455290` | [`orig_455290_side_check · orig_events`](../src/game/orig_events.cpp#L1547) | Name |
| `0x455290` | [`orig_8e6290_step · orig_events`](../src/game/orig_events.cpp#L4183) | Site |
| `0x4553e0` | [`orig_4553e0_can_ally · orig_orders`](../src/game/orig_orders.cpp#L236) | Name |
| `0x455480` | [`orig_455480_uncloak_remaining · orig_combat`](../src/game/orig_combat.cpp#L493) | Name |
| `0x455510` | [`orig_455510_unit_pick · orig_orders`](../src/game/orig_orders.cpp#L352) | Name |
| `0x455750` | [`orig_455750_unit_cancel · orig_orders`](../src/game/orig_orders.cpp#L397) | Name |
| `0x455870` | [`orig_455870_add_unit · orig_air`](../src/game/orig_air.cpp#L300) | Name |
| `0x45593e` | [`orig_45593e_carryall_counters · orig_air`](../src/game/orig_air.cpp#L289) | Name |
| `0x45593e` | [`orig_455870_add_unit · orig_air`](../src/game/orig_air.cpp#L300) | Port log |
| `0x45593e` | [`enter_dying · orig_air`](../src/game/orig_air.cpp#L45) | Site |
| `0x45593e` | [`orig_reseat_at_rest · orig_move`](../src/game/orig_move.cpp#L1102) | Site |
| `0x45593e` | [`orig_46d2e0_change_owner · orig_states`](../src/game/orig_states.cpp#L354) | Site |
| `0x45593e` | [`orig_dispatch_state · orig_states`](../src/game/orig_states.cpp#L979) | Site |
| `0x45593e` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Site |
| `0x45593e` | [`GameWorld::load_skirmish · world`](../src/game/world.cpp#L494) | Site |
| `0x455fc0` | [`orig_455fc0_bldg_pick · orig_orders`](../src/game/orig_orders.cpp#L286) | Name |
| `0x4560f0` | [`orig_4560f0_bldg_cancel · orig_orders`](../src/game/orig_orders.cpp#L315) | Name |
| `0x456210` | [`orig_456210_concrete_tile · orig_map`](../src/game/orig_map.cpp#L207) | Name |
| `0x456210` | [`concrete_456210 · orig_events`](../src/game/orig_events.cpp#L2506) | Site |
| `0x456210` | [`GameWorld::lay_concrete_456210 · world`](../src/game/world.cpp#L54) | Site |
| `0x456210` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Site |
| `0x456210` | [`GameWorld::load_multiplayer · world`](../src/game/world.cpp#L781) | Site |
| `0x456210` | [`GameWorld::load_skirmish · world`](../src/game/world.cpp#L494) | Site |
| `0x4563ef` | [`orig_4563ef_free_harvester · orig_air`](../src/game/orig_air.cpp#L1387) | Name |
| `0x4563ef` | [`orig_4563ef_init · orig_building`](../src/game/orig_building.cpp#L241) | Name |
| `0x4563ef` | [`init_extent_bytes · orig_building`](../src/game/orig_building.cpp#L193) | Site |
| `0x4563ef` | [`orig_init_untracked · orig_building`](../src/game/orig_building.cpp#L293) | Site |
| `0x4563ef` | [`sync_mirror · orig_building`](../src/game/orig_building.cpp#L43) | Site |
| `0x4563ef` | [`orig_sync_objects · orig_map`](../src/game/orig_map.cpp#L511) | Site |
| `0x4563ef` | [`GameWorld::create_building_4563b0 · world`](../src/game/world.cpp#L90) | Site |
| `0x4563ef` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Site |
| `0x4563ef` | [`GameWorld::load_multiplayer · world`](../src/game/world.cpp#L781) | Site |
| `0x4563ef` | [`GameWorld::load_skirmish · world`](../src/game/world.cpp#L494) | Site |
| `0x456a30` | [`GameWorld::spawn_bullet · world`](../src/game/world.cpp#L3797) | Port log |
| `0x456a30` | [`orig_494cd0_death_hand · orig_air`](../src/game/orig_air.cpp#L629) | Site |
| `0x456a30` | [`orig_49ca10_kill_building · orig_building`](../src/game/orig_building.cpp#L374) | Site |
| `0x456a30` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x456ee0` | [`orig_456ee0_sell · orig_building`](../src/game/orig_building.cpp#L344) | Name |
| `0x456ee0` | [`sync_mirror · orig_building`](../src/game/orig_building.cpp#L43) | Site |
| `0x456fb0` | [`orig_457810_process_order · orig_orders`](../src/game/orig_orders.cpp#L541) | Site |
| `0x456fd0` | [`GameWorld::starport_add_to_basket_for · world`](../src/game/world.cpp#L4399) | Site |
| `0x4570d0` | [`GameWorld::starport_remove_from_basket_for · world`](../src/game/world.cpp#L4423) | Site |
| `0x457140` | [`orig_457140_starport_purchase · orig_air`](../src/game/orig_air.cpp#L1423) | Name |
| `0x4572f0` | [`orig_4572f0_starport_cancel · orig_orders`](../src/game/orig_orders.cpp#L420) | Name |
| `0x457350` | [`orig_457350_upgrade_pick · orig_orders`](../src/game/orig_orders.cpp#L430) | Name |
| `0x457490` | [`orig_457490_upgrade_cancel · orig_orders`](../src/game/orig_orders.cpp#L474) | Name |
| `0x457580` | [`orig_457580_scatter · orig_orders`](../src/game/orig_orders.cpp#L167) | Name |
| `0x457580` | [`mirror_order_from_state · orig_orders`](../src/game/orig_orders.cpp#L125) | Site |
| `0x4576b0` | [`orig_4576b0_stop · orig_orders`](../src/game/orig_orders.cpp#L206) | Name |
| `0x4576b0` | [`mirror_order_from_state · orig_orders`](../src/game/orig_orders.cpp#L125) | Site |
| `0x457710` | [`orig_457710_building_stop · orig_orders`](../src/game/orig_orders.cpp#L228) | Name |
| `0x457740` | [`orig_457740_squares_free · orig_orders`](../src/game/orig_orders.cpp#L336) | Name |
| `0x457810` | [`orig_457810_process_order · orig_orders`](../src/game/orig_orders.cpp#L541) | Name |
| `0x457810` | [`orig_457810_deploy · orig_states`](../src/game/orig_states.cpp#L1094) | Name |
| `0x457810` | [`bridge_enter_order · orig_move`](../src/game/orig_move.cpp#L1120) | Site |
| `0x457810` | [`bridge_goal · orig_move`](../src/game/orig_move.cpp#L1156) | Site |
| `0x457810` | [`mirror_order_from_state · orig_orders`](../src/game/orig_orders.cpp#L125) | Site |
| `0x457810` | [`on_order_entered · orig_states`](../src/game/orig_states.cpp#L1065) | Site |
| `0x457810` | [`sync_order · orig_states`](../src/game/orig_states.cpp#L1038) | Site |
| `0x457810` | [`take_over_inputs · orig_states`](../src/game/orig_states.cpp#L965) | Site |
| `0x457810` | [`GameWorld::place_building · world`](../src/game/world.cpp#L2771) | Site |
| `0x458e90` | [`orig_458e90_on_removed · orig_air`](../src/game/orig_air.cpp#L838) | Name |
| `0x458e90` | [`orig_458e90_building_removed · orig_building`](../src/game/orig_building.cpp#L761) | Name |
| `0x458e90` | [`GameWorld::step · world`](../src/game/world.cpp#L2975) | Site |
| `0x458e90` | [`GameWorld::step_explosion_one · world`](../src/game/world.cpp#L4279) | Site |
| `0x459b50` | [`orig_459b50_ally_selected · orig_orders`](../src/game/orig_orders.cpp#L1102) | Name |
| `0x45a2b0` | [`orig_421cf0_starport · orig_ai`](../src/game/orig_ai.cpp#L1650) | Site |
| `0x45a2b0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x45a2b0` | [`GameWorld::starport_purchase_basket · world`](../src/game/world.cpp#L1883) | Site |
| `0x45bf00` | [`GameWorld::submit_ai_order · world`](../src/game/world.cpp#L4949) | Site |
| `0x45d550` | [`orig_45d550_particles · orig_render`](../src/game/orig_render.cpp#L312) | Name |
| `0x45d730` | [`orig_45d730_worm_trail · orig_air`](../src/game/orig_air.cpp#L1712) | Name |
| `0x45de30` | [`orig_45de30_next_square · orig_path`](../src/game/orig_path.cpp#L242) | Name |
| `0x45deb0` | [`orig_45deb0_turn · orig_path`](../src/game/orig_path.cpp#L256) | Name |
| `0x45dee0` | [`orig_45dee0_free_adjacent · orig_move`](../src/game/orig_move.cpp#L306) | Name |
| `0x45dfe0` | [`orig_45dfe0_dir · orig_combat`](../src/game/orig_combat.cpp#L391) | Name |
| `0x45e020` | [`orig_45e020_dir · orig_move`](../src/game/orig_move.cpp#L176) | Name |
| `0x45e0e0` | [`orig_45e0e0_best_angle · orig_path`](../src/game/orig_path.cpp#L265) | Name |
| `0x45e1a0` | [`orig_45e1a0_follow_wall · orig_path`](../src/game/orig_path.cpp#L405) | Name |
| `0x45e3b0` | [`orig_45e3b0_follow_both · orig_path`](../src/game/orig_path.cpp#L454) | Name |
| `0x45e890` | [`orig_45e890_closest · orig_path`](../src/game/orig_path.cpp#L376) | Name |
| `0x45e960` | [`orig_45e960_scan_line · orig_path`](../src/game/orig_path.cpp#L336) | Name |
| `0x45eaf0` | [`orig_45eaf0_find_route · orig_path`](../src/game/orig_path.cpp#L550) | Name |
| `0x45f970` | [`orig_45f970_remove_loops · orig_path`](../src/game/orig_path.cpp#L833) | Name |
| `0x45fa10` | [`orig_45fa10_drop_corners · orig_path`](../src/game/orig_path.cpp#L856) | Name |
| `0x45fb00` | [`orig_45fb00_straighten · orig_path`](../src/game/orig_path.cpp#L887) | Name |
| `0x45fcc0` | [`orig_45fcc0_smooth_route · orig_path`](../src/game/orig_path.cpp#L937) | Name |
| `0x45fd40` | [`orig_45fd40_line_setup · orig_path`](../src/game/orig_path.cpp#L292) | Name |
| `0x45fe20` | [`orig_45fe20_line_step · orig_path`](../src/game/orig_path.cpp#L320) | Name |

## 0x46xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x46bd40` | [`orig_46bd40_alloc_index · orig_move`](../src/game/orig_move.cpp#L933) | Name |
| `0x46bd40` | [`unit_field_set · orig_events`](../src/game/orig_events.cpp#L242) | Site |
| `0x46bd40` | [`GameWorld::create_building_4563b0 · world`](../src/game/world.cpp#L90) | Site |
| `0x46bdb0` | [`orig_46bdb0_free_index · orig_move`](../src/game/orig_move.cpp#L945) | Name |
| `0x46bdb0` | [`GameWorld::step_explosion_one · world`](../src/game/world.cpp#L4279) | Site |
| `0x46be50` | [`orig_46be50_base_rect · orig_ai`](../src/game/orig_ai.cpp#L412) | Name |
| `0x46be50` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x46bff0` | [`GameWorld::validate_side_queues_and_prereqs · world`](../src/game/world.cpp#L2476) | Site |
| `0x46c450` | [`orig_46c450_my_building · orig_production`](../src/game/orig_production.cpp#L146) | Name |
| `0x46c640` | [`GameWorld::validate_side_queues_and_prereqs · world`](../src/game/world.cpp#L2476) | Site |
| `0x46c680` | [`GameWorld::validate_side_queues_and_prereqs · world`](../src/game/world.cpp#L2476) | Site |
| `0x46c6d0` | [`GameWorld::validate_side_queues_and_prereqs · world`](../src/game/world.cpp#L2476) | Site |
| `0x46c720` | [`orig_46c720_spend · orig_production`](../src/game/orig_production.cpp#L134) | Name |
| `0x46c720` | [`GameWorld::spend_money · world`](../src/game/world.cpp#L2057) | Site |
| `0x46c790` | [`orig_46d6d0_capture · orig_building`](../src/game/orig_building.cpp#L815) | Site |
| `0x46c790` | [`GameWorld::add_spice · world`](../src/game/world.cpp#L2088) | Site |
| `0x46c7b0` | [`orig_458e90_building_removed · orig_building`](../src/game/orig_building.cpp#L761) | Site |
| `0x46c7b0` | [`GameWorld::pickup_crate · world`](../src/game/world.cpp#L4662) | Site |
| `0x46c7d0` | [`GameWorld::step_economy_and_production · world`](../src/game/world.cpp#L3215) | Port log |
| `0x46c7d0` | [`GameWorld::update_spice_storage · world`](../src/game/world.cpp#L2101) | Site |
| `0x46ca00` | [`GameWorld::recalc_power · world`](../src/game/world.cpp#L2423) | Site |
| `0x46cb00` | [`orig_8dc980_held_keys_frame · orig_input`](../src/game/orig_input.cpp#L1215) | Site |
| `0x46cb00` | [`GameWorld::select_in_box · world`](../src/game/world.cpp#L1517) | Site |
| `0x46cb20` | [`orig_8dc980_held_keys_frame · orig_input`](../src/game/orig_input.cpp#L1215) | Site |
| `0x46cb20` | [`GameWorld::select_in_box · world`](../src/game/world.cpp#L1517) | Site |
| `0x46cb40` | [`orig_46cb40_select_team · orig_input`](../src/game/orig_input.cpp#L334) | Name |
| `0x46cb40` | [`GameWorld::select_in_box · world`](../src/game/world.cpp#L1517) | Site |
| `0x46cbd0` | [`orig_46cbd0_center_team · orig_input`](../src/game/orig_input.cpp#L413) | Name |
| `0x46cd00` | [`orig_46cd00_add_to_queue · orig_air`](../src/game/orig_air.cpp#L747) | Name |
| `0x46ce00` | [`orig_46ce00_job · orig_air`](../src/game/orig_air.cpp#L719) | Name |
| `0x46ce70` | [`orig_46ce70_nearest · orig_air`](../src/game/orig_air.cpp#L705) | Name |
| `0x46cf10` | [`orig_46cf10_airstrike_origin · orig_air`](../src/game/orig_air.cpp#L1561) | Name |
| `0x46d180` | [`orig_46d180_update_queue · orig_air`](../src/game/orig_air.cpp#L770) | Name |
| `0x46d2e0` | [`orig_46d2e0_change_owner · orig_states`](../src/game/orig_states.cpp#L354) | Name |
| `0x46d2e0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x46d2e0` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x46d6d0` | [`orig_46d6d0_capture · orig_building`](../src/game/orig_building.cpp#L815) | Name |
| `0x46d6d0` | [`orig_46d6d0_capture · orig_states`](../src/game/orig_states.cpp#L431) | Name |
| `0x46d6d0` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x46d6d0` | [`GameWorld::select_in_box · world`](../src/game/world.cpp#L1517) | Site |
| `0x46d9a0` | [`orig_46d9a0_remove_primary · orig_building`](../src/game/orig_building.cpp#L166) | Name |
| `0x46dc8e` | [`orig_46dc8e_cancel_frigate_deliveries · orig_air`](../src/game/orig_air.cpp#L1459) | Name |
| `0x46ddc0` | [`GameWorld::step_starport_for_side · world`](../src/game/world.cpp#L3176) | Port log |
| `0x46def0` | [`orig_46def0_deliveries · orig_air`](../src/game/orig_air.cpp#L1465) | Name |
| `0x46e3f0` | [`orig_46e3f0_base_position · orig_ai`](../src/game/orig_ai.cpp#L3856) | Name |
| `0x46e3f0` | [`orig_41b250_activate_ai · orig_ai`](../src/game/orig_ai.cpp#L594) | Site |
| `0x46e6b0` | [`orig_46e6b0_destroy_side · orig_orders`](../src/game/orig_orders.cpp#L501) | Name |
| `0x46e740` | [`orig_46e740_next_of_group · orig_building`](../src/game/orig_building.cpp#L58) | Name |
| `0x46e7a0` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Port log |
| `0x46e9c0` | [`orig_46e9c0_ai_takeover · orig_orders`](../src/game/orig_orders.cpp#L526) | Name |
| `0x46eac0` | [`orig_46eac0_refund · orig_air`](../src/game/orig_air.cpp#L1405) | Name |
| `0x46eaf0` | [`orig_46eac0_refund · orig_air`](../src/game/orig_air.cpp#L1405) | Site |
| `0x46eaf0` | [`state15 · orig_air`](../src/game/orig_air.cpp#L947) | Site |
| `0x46eb00` | [`orig_46eb00_drop_targets · orig_orders`](../src/game/orig_orders.cpp#L256) | Name |

## 0x49xxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x4936a0` | [`orig_4936a0_get_next_square · orig_move`](../src/game/orig_move.cpp#L357) | Name |
| `0x4936a0` | [`orig_4936a0_detour_route · orig_path`](../src/game/orig_path.cpp#L1027) | Name |
| `0x4936a0` | [`orig_4936a0_fresh_route · orig_path`](../src/game/orig_path.cpp#L957) | Name |
| `0x4936a0` | [`bridge_after · orig_move`](../src/game/orig_move.cpp#L1052) | Site |
| `0x4936a0` | [`orig_sync_legacy_fields · orig_move`](../src/game/orig_move.cpp#L1026) | Site |
| `0x4936a0` | [`GameWorld::orig_move_to · world`](../src/game/world.cpp#L1314) | Site |
| `0x493eb0` | [`orig_493eb0_turn_body · orig_move`](../src/game/orig_move.cpp#L257) | Name |
| `0x493eb0` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x493eb0` | [`orig_494260_reserve_block_to · orig_map`](../src/game/orig_map.cpp#L631) | Site |
| `0x493f40` | [`orig_493f40_turn_turret · orig_move`](../src/game/orig_move.cpp#L278) | Name |
| `0x493fd0` | [`orig_493fd0_turn_bldg_turret · orig_combat`](../src/game/orig_combat.cpp#L1338) | Name |
| `0x494050` | [`orig_494050_set_action · orig_states`](../src/game/orig_states.cpp#L267) | Name |
| `0x4940d0` | [`orig_4940d0_infantry_anim · orig_states`](../src/game/orig_states.cpp#L278) | Name |
| `0x494210` | [`orig_494210_idle_turret · orig_combat`](../src/game/orig_combat.cpp#L873) | Name |
| `0x494260` | [`orig_494260_release_block_from · orig_map`](../src/game/orig_map.cpp#L666) | Name |
| `0x494260` | [`orig_494260_reserve_block_to · orig_map`](../src/game/orig_map.cpp#L631) | Name |
| `0x494260` | [`orig_494260_move_unit · orig_move`](../src/game/orig_move.cpp#L589) | Name |
| `0x494260` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x494260` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x494260` | [`release_from_and_advance · orig_move`](../src/game/orig_move.cpp#L575) | Site |
| `0x494cd0` | [`orig_494cd0_death_hand · orig_air`](../src/game/orig_air.cpp#L629) | Name |
| `0x494cd0` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x494cd0` | [`GameWorld::step_units · world`](../src/game/world.cpp#L3518) | Site |
| `0x494fd0` | [`orig_494fd0_move_air · orig_air`](../src/game/orig_air.cpp#L498) | Name |
| `0x494fd0` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x494fd0` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x494fd0` | [`GameWorld::step_units · world`](../src/game/world.cpp#L3518) | Site |
| `0x4954a0` | [`orig_494fd0_move_air · orig_air`](../src/game/orig_air.cpp#L498) | Site |
| `0x4954b0` | [`orig_4954b0_turn · orig_air`](../src/game/orig_air.cpp#L473) | Name |
| `0x4954b0` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x495560` | [`orig_495560_move_unit_simple · orig_move`](../src/game/orig_move.cpp#L717) | Name |
| `0x495560` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x495560` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x495560` | [`release_from_and_advance · orig_move`](../src/game/orig_move.cpp#L575) | Site |
| `0x495b90` | [`orig_495b90_shoot_target · orig_combat`](../src/game/orig_combat.cpp#L747) | Name |
| `0x495b90` | [`GameWorld::fire_weapon · world`](../src/game/world.cpp#L3879) | Port log |
| `0x495b90` | [`reveal_shooter · orig_combat`](../src/game/orig_combat.cpp#L723) | Site |
| `0x495b90` | [`GameWorld::shot_scatter · world`](../src/game/world.cpp#L3868) | Site |
| `0x495b90` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x496030` | [`orig_496030_bldg · orig_combat`](../src/game/orig_combat.cpp#L1503) | Name |
| `0x496030` | [`orig_496030_bldg_shoot · orig_combat`](../src/game/orig_combat.cpp#L1352) | Name |
| `0x496030` | [`GameWorld::fire_weapon · world`](../src/game/world.cpp#L3879) | Port log |
| `0x496480` | [`orig_496480_fire_or_scan · orig_combat`](../src/game/orig_combat.cpp#L806) | Name |
| `0x496480` | [`orig_496480_fire_or_scan_bridged · orig_combat`](../src/game/orig_combat.cpp#L859) | Name |
| `0x496790` | [`orig_496790_bldg · orig_combat`](../src/game/orig_combat.cpp#L1499) | Name |
| `0x496790` | [`orig_496790_bldg_fire_or_scan · orig_combat`](../src/game/orig_combat.cpp#L1418) | Name |
| `0x496b00` | [`orig_496b00_attack_unit · orig_combat`](../src/game/orig_combat.cpp#L893) | Name |
| `0x496d10` | [`orig_496d10_attack_building · orig_combat`](../src/game/orig_combat.cpp#L931) | Name |
| `0x496ff0` | [`orig_496ff0_attack_tile · orig_combat`](../src/game/orig_combat.cpp#L1005) | Name |
| `0x497090` | [`orig_497090 · orig_building`](../src/game/orig_building.cpp#L588) | Name |
| `0x4970f0` | [`orig_4970f0_in_range · orig_combat`](../src/game/orig_combat.cpp#L318) | Name |
| `0x497140` | [`orig_497140_can_bldg_attack_tile · orig_combat`](../src/game/orig_combat.cpp#L355) | Name |
| `0x497270` | [`orig_497270_can_unit_attack_tile · orig_combat`](../src/game/orig_combat.cpp#L345) | Name |
| `0x497390` | [`orig_497390_closest_bldg_tile · orig_combat`](../src/game/orig_combat.cpp#L366) | Name |
| `0x497550` | [`orig_496d10_attack_building · orig_combat`](../src/game/orig_combat.cpp#L931) | Site |
| `0x4975d0` | [`orig_4975d0 · orig_building`](../src/game/orig_building.cpp#L548) | Name |
| `0x4976b0` | [`orig_4976b0 · orig_building`](../src/game/orig_building.cpp#L564) | Name |
| `0x4979a0` | [`orig_4979a0_walk_out · orig_building`](../src/game/orig_building.cpp#L445) | Name |
| `0x497af0` | [`orig_497af0_move_aside · orig_move`](../src/game/orig_move.cpp#L336) | Name |
| `0x497b90` | [`orig_497b90_delivery_done · orig_ai`](../src/game/orig_ai.cpp#L2284) | Name |
| `0x497b90` | [`orig_497b90_state11_air · orig_air`](../src/game/orig_air.cpp#L1231) | Name |
| `0x497b90` | [`orig_497b90_state2_carrier · orig_air`](../src/game/orig_air.cpp#L850) | Name |
| `0x497b90` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Name |
| `0x497b90` | [`orig_497b90_header · orig_combat`](../src/game/orig_combat.cpp#L1021) | Name |
| `0x497b90` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Name |
| `0x497b90` | [`orig_497b90_harvest_spice · orig_map`](../src/game/orig_map.cpp#L253) | Name |
| `0x497b90` | [`orig_497b90_mcv_deploy · orig_map`](../src/game/orig_map.cpp#L684) | Name |
| `0x497b90` | [`orig_497b90_state7_move · orig_move`](../src/game/orig_move.cpp#L799) | Name |
| `0x497b90` | [`orig_497b90_state8_nudge · orig_move`](../src/game/orig_move.cpp#L813) | Name |
| `0x497b90` | [`orig_497b90_state9_move_aside · orig_move`](../src/game/orig_move.cpp#L860) | Name |
| `0x497b90` | [`orig_497b90_stateA_clear_obstacle · orig_move`](../src/game/orig_move.cpp#L912) | Name |
| `0x497b90` | [`orig_dispatch_air_state · orig_air`](../src/game/orig_air.cpp#L1072) | Port log |
| `0x497b90` | [`state15 · orig_air`](../src/game/orig_air.cpp#L947) | Port log |
| `0x497b90` | [`state7_air · orig_air`](../src/game/orig_air.cpp#L910) | Port log |
| `0x497b90` | [`state2 · orig_combat`](../src/game/orig_combat.cpp#L1146) | Port log |
| `0x497b90` | [`state3 · orig_combat`](../src/game/orig_combat.cpp#L1179) | Port log |
| `0x497b90` | [`state45_result · orig_combat`](../src/game/orig_combat.cpp#L1255) | Port log |
| `0x497b90` | [`state_10 · orig_states`](../src/game/orig_states.cpp#L637) | Port log |
| `0x497b90` | [`state_12 · orig_states`](../src/game/orig_states.cpp#L660) | Port log |
| `0x497b90` | [`state_17 · orig_states`](../src/game/orig_states.cpp#L672) | Port log |
| `0x497b90` | [`state_18 · orig_states`](../src/game/orig_states.cpp#L732) | Port log |
| `0x497b90` | [`state_19 · orig_states`](../src/game/orig_states.cpp#L769) | Port log |
| `0x497b90` | [`state_1a · orig_states`](../src/game/orig_states.cpp#L821) | Port log |
| `0x497b90` | [`state_1e · orig_states`](../src/game/orig_states.cpp#L848) | Port log |
| `0x497b90` | [`state_1f · orig_states`](../src/game/orig_states.cpp#L878) | Port log |
| `0x497b90` | [`state_20 · orig_states`](../src/game/orig_states.cpp#L913) | Port log |
| `0x497b90` | [`state_21 · orig_states`](../src/game/orig_states.cpp#L950) | Port log |
| `0x497b90` | [`state_b · orig_states`](../src/game/orig_states.cpp#L443) | Port log |
| `0x497b90` | [`state_c · orig_states`](../src/game/orig_states.cpp#L452) | Port log |
| `0x497b90` | [`state_d · orig_states`](../src/game/orig_states.cpp#L518) | Port log |
| `0x497b90` | [`state_e · orig_states`](../src/game/orig_states.cpp#L570) | Port log |
| `0x497b90` | [`state_f · orig_states`](../src/game/orig_states.cpp#L606) | Port log |
| `0x497b90` | [`GameWorld::step_units · world`](../src/game/world.cpp#L3518) | Site |
| `0x497e1a` | [`orig_497b90_delivery_done · orig_ai`](../src/game/orig_ai.cpp#L2284) | Site |
| `0x497e1a` | [`orig_497b90_state2_carrier · orig_air`](../src/game/orig_air.cpp#L850) | Site |
| `0x497e1a` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x497e1a` | [`orig_dispatch_air_state · orig_air`](../src/game/orig_air.cpp#L1072) | Site |
| `0x497e1a` | [`state15 · orig_air`](../src/game/orig_air.cpp#L947) | Site |
| `0x497e1a` | [`state7_air · orig_air`](../src/game/orig_air.cpp#L910) | Site |
| `0x497e1a` | [`orig_497b90_header · orig_combat`](../src/game/orig_combat.cpp#L1021) | Site |
| `0x497e1a` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x497e1a` | [`state2 · orig_combat`](../src/game/orig_combat.cpp#L1146) | Site |
| `0x497e1a` | [`state3 · orig_combat`](../src/game/orig_combat.cpp#L1179) | Site |
| `0x497e1a` | [`state45_result · orig_combat`](../src/game/orig_combat.cpp#L1255) | Site |
| `0x497e1a` | [`orig_497b90_state9_move_aside · orig_move`](../src/game/orig_move.cpp#L860) | Site |
| `0x497e1a` | [`orig_497b90_stateA_clear_obstacle · orig_move`](../src/game/orig_move.cpp#L912) | Site |
| `0x497e1a` | [`state_10 · orig_states`](../src/game/orig_states.cpp#L637) | Site |
| `0x497e1a` | [`state_12 · orig_states`](../src/game/orig_states.cpp#L660) | Site |
| `0x497e1a` | [`state_17 · orig_states`](../src/game/orig_states.cpp#L672) | Site |
| `0x497e1a` | [`state_18 · orig_states`](../src/game/orig_states.cpp#L732) | Site |
| `0x497e1a` | [`state_19 · orig_states`](../src/game/orig_states.cpp#L769) | Site |
| `0x497e1a` | [`state_1a · orig_states`](../src/game/orig_states.cpp#L821) | Site |
| `0x497e1a` | [`state_1e · orig_states`](../src/game/orig_states.cpp#L848) | Site |
| `0x497e1a` | [`state_1f · orig_states`](../src/game/orig_states.cpp#L878) | Site |
| `0x497e1a` | [`state_20 · orig_states`](../src/game/orig_states.cpp#L913) | Site |
| `0x497e1a` | [`state_21 · orig_states`](../src/game/orig_states.cpp#L950) | Site |
| `0x497e1a` | [`state_c · orig_states`](../src/game/orig_states.cpp#L452) | Site |
| `0x497e1a` | [`state_d · orig_states`](../src/game/orig_states.cpp#L518) | Site |
| `0x497e1a` | [`state_e · orig_states`](../src/game/orig_states.cpp#L570) | Site |
| `0x497e1a` | [`state_f · orig_states`](../src/game/orig_states.cpp#L606) | Site |
| `0x497e1a` | [`GameWorld::add_spice · world`](../src/game/world.cpp#L2088) | Site |
| `0x497e1a` | [`GameWorld::place_mcv_conyard · world`](../src/game/world.cpp#L2276) | Site |
| `0x49886b` | [`orig_49886b_carryall_drop · orig_map`](../src/game/orig_map.cpp#L243) | Name |
| `0x49886b` | [`state15 · orig_air`](../src/game/orig_air.cpp#L947) | Site |
| `0x498ce5` | [`state3 · orig_combat`](../src/game/orig_combat.cpp#L1179) | Site |
| `0x499e29` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x499e29` | [`GameWorld::step_units · world`](../src/game/world.cpp#L3518) | Site |
| `0x49b3f1` | [`state_1f · orig_states`](../src/game/orig_states.cpp#L878) | Site |
| `0x49b7f0` | [`orig_49b7f0_update_building · orig_building`](../src/game/orig_building.cpp#L601) | Name |
| `0x49b7f0` | [`orig_49b7f0_reload_and_target · orig_combat`](../src/game/orig_combat.cpp#L1471) | Name |
| `0x49be60` | [`orig_49be60_spice_blob · orig_map`](../src/game/orig_map.cpp#L276) | Name |
| `0x49be60` | [`GameWorld::step_projectile_one · world`](../src/game/world.cpp#L3934) | Port log |
| `0x49be60` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x49ca10` | [`orig_49ca10_kill_building · orig_building`](../src/game/orig_building.cpp#L374) | Name |
| `0x49ca10` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x49ca10` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x49cde0` | [`orig_49cde0_air_part · orig_air`](../src/game/orig_air.cpp#L808) | Name |
| `0x49cde0` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Port log |
| `0x49cde0` | [`orig_49d2e0_damage_tiles · orig_combat`](../src/game/orig_combat.cpp#L1511) | Site |
| `0x49cde0` | [`change_tile_full · orig_events`](../src/game/orig_events.cpp#L2330) | Site |
| `0x49cde0` | [`GameWorld::release_unit_tile_claims · world`](../src/game/world.cpp#L3360) | Site |
| `0x49cde0` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x49d170` | [`orig_49d170_closest · orig_events`](../src/game/orig_events.cpp#L2486) | Name |
| `0x49d170` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x49d280` | [`orig_49d280_on_building · orig_move`](../src/game/orig_move.cpp#L167) | Name |
| `0x49d2e0` | [`orig_49d2e0_damage_tiles · orig_combat`](../src/game/orig_combat.cpp#L1511) | Name |
| `0x49d2e0` | [`orig_49b7f0_update_building · orig_building`](../src/game/orig_building.cpp#L601) | Site |
| `0x49d2e0` | [`orig_497b90_state11 · orig_combat`](../src/game/orig_combat.cpp#L1302) | Site |
| `0x49d2e0` | [`GameWorld::count_building_kill · world`](../src/game/world.cpp#L3506) | Site |
| `0x49d2e0` | [`GameWorld::damage_tiles_49d2e0 · world`](../src/game/world.cpp#L4158) | Site |
| `0x49d2e0` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x49d2e0` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x49d2e0` | [`GameWorld::step_units · world`](../src/game/world.cpp#L3518) | Site |
| `0x49d82b` | [`orig_49d2e0_damage_tiles · orig_combat`](../src/game/orig_combat.cpp#L1511) | Site |
| `0x49d82b` | [`GameWorld::damage_tiles_49d2e0 · world`](../src/game/world.cpp#L4158) | Site |
| `0x49dd42` | [`GameWorld::damage_tiles_49d2e0 · world`](../src/game/world.cpp#L4158) | Site |
| `0x49deb0` | [`GameWorld::set_unit_state · world`](../src/game/world.cpp#L1936) | Port log |
| `0x49deb0` | [`orig_41c3e0_group_new_units · orig_ai`](../src/game/orig_ai.cpp#L2319) | Site |
| `0x49deb0` | [`bridge_enter_order · orig_move`](../src/game/orig_move.cpp#L1120) | Site |
| `0x49deb0` | [`bridge_goal · orig_move`](../src/game/orig_move.cpp#L1156) | Site |
| `0x49deb0` | [`orig_46d2e0_change_owner · orig_states`](../src/game/orig_states.cpp#L354) | Site |
| `0x49deb0` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x49e120` | [`orig_49e120_bldg_set_state · orig_orders`](../src/game/orig_orders.cpp#L221) | Name |
| `0x49e120` | [`set_bstate · orig_building`](../src/game/orig_building.cpp#L37) | Site |
| `0x49e140` | [`orig_49e140_is_moving · orig_move`](../src/game/orig_move.cpp#L160) | Name |
| `0x49e290` | [`orig_49e290_free_square_near · orig_states`](../src/game/orig_states.cpp#L229) | Name |
| `0x49e6b0` | [`orig_49e6b0_edge · orig_air`](../src/game/orig_air.cpp#L266) | Name |
| `0x49e770` | [`orig_49e770_airstrike · orig_air`](../src/game/orig_air.cpp#L1617) | Name |
| `0x49e860` | [`orig_49e860_death_hand · orig_air`](../src/game/orig_air.cpp#L1638) | Name |
| `0x49f240` | [`orig_49f240_selection_voice · orig_input`](../src/game/orig_input.cpp#L422) | Name |
| `0x49f4a0` | [`orig_49f4a0_can_take_order · orig_move`](../src/game/orig_move.cpp#L150) | Name |
| `0x49f580` | [`orig_49f580_cloak · orig_combat`](../src/game/orig_combat.cpp#L413) | Name |
| `0x49f5c0` | [`orig_49f5c0_uncloak · orig_combat`](../src/game/orig_combat.cpp#L422) | Name |
| `0x49f5f0` | [`orig_49f5f0_is_cloaked · orig_combat`](../src/game/orig_combat.cpp#L406) | Name |
| `0x49f610` | [`orig_49f610_update_cloak · orig_combat`](../src/game/orig_combat.cpp#L460) | Name |
| `0x49f750` | [`orig_49f750_detect · orig_combat`](../src/game/orig_combat.cpp#L435) | Name |
| `0x49f8f0` | [`orig_49f8f0_crush · orig_combat`](../src/game/orig_combat.cpp#L1679) | Name |
| `0x49f8f0` | [`GameWorld::kill_unit · world`](../src/game/world.cpp#L3378) | Site |
| `0x49fa50` | [`orig_49fa50_crush_test · orig_combat`](../src/game/orig_combat.cpp#L1711) | Name |

## 0x4axxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x4a45d0` | [`GameWorld::load_mission · world`](../src/game/world.cpp#L330) | Port log |
| `0x4a4740` | [`orig_4a4740_building · orig_states`](../src/game/orig_states.cpp#L93) | Name |
| `0x4a47f0` | [`orig_4a47f0_adjacent_square · orig_states`](../src/game/orig_states.cpp#L143) | Name |
| `0x4a4900` | [`orig_4a4900_enemy_unit_in_range · orig_combat`](../src/game/orig_combat.cpp#L526) | Name |
| `0x4a4900` | [`orig_4a4900_scan · orig_combat`](../src/game/orig_combat.cpp#L1493) | Name |
| `0x4a4fd0` | [`orig_4a4fd0_enemy_bldg_in_range · orig_combat`](../src/game/orig_combat.cpp#L663) | Name |
| `0x4a5270` | [`orig_4a5270_unit_at · orig_input`](../src/game/orig_input.cpp#L223) | Name |
| `0x4a5270` | [`orig_4a5270_unit_on_tile · orig_move`](../src/game/orig_move.cpp#L183) | Name |
| `0x4a54a0` | [`orig_4a54a0_next_unit_on_tile · orig_move`](../src/game/orig_move.cpp#L238) | Name |
| `0x4a5640` | [`orig_4a5640_building_at · orig_input`](../src/game/orig_input.cpp#L277) | Name |
| `0x4a5790` | [`orig_4a5790_deselect_all · orig_input`](../src/game/orig_input.cpp#L295) | Name |
| `0x4a57c0` | [`orig_4a57c0_any_selected_unit · orig_input`](../src/game/orig_input.cpp#L145) | Name |
| `0x4a57f0` | [`orig_4a57f0_any_selected_behavior · orig_input`](../src/game/orig_input.cpp#L207) | Name |
| `0x4a5830` | [`orig_4a5830_any_selected_building · orig_input`](../src/game/orig_input.cpp#L157) | Name |
| `0x4a5860` | [`orig_4a5860_first_selected_turret · orig_input`](../src/game/orig_input.cpp#L149) | Name |
| `0x4a58b0` | [`orig_4a58b0_any_selected_armed · orig_input`](../src/game/orig_input.cpp#L161) | Name |
| `0x4a58f0` | [`orig_4a58f0_any_selected_armed_except · orig_input`](../src/game/orig_input.cpp#L168) | Name |
| `0x4a5940` | [`orig_4a5940_any_selected_not_infantry · orig_input`](../src/game/orig_input.cpp#L176) | Name |
| `0x4a5980` | [`orig_4a5980_any_selected_infantry · orig_input`](../src/game/orig_input.cpp#L183) | Name |
| `0x4a59c0` | [`orig_4a59c0_all_selected_behavior · orig_input`](../src/game/orig_input.cpp#L190) | Name |
| `0x4a5a10` | [`orig_4a5a10_any_selected_crusher · orig_input`](../src/game/orig_input.cpp#L200) | Name |
| `0x4a5a50` | [`orig_4a5a50_select_unit · orig_input`](../src/game/orig_input.cpp#L299) | Name |
| `0x4a5a50` | [`GameWorld::select_in_box · world`](../src/game/world.cpp#L1517) | Site |
| `0x4a5ab0` | [`orig_4a5ab0_select_building · orig_input`](../src/game/orig_input.cpp#L310) | Name |
| `0x4a5ae0` | [`orig_4a5ae0_box_select · orig_input`](../src/game/orig_input.cpp#L316) | Name |
| `0x4a5c00` | [`orig_4a5c00_center_units · orig_input`](../src/game/orig_input.cpp#L379) | Name |
| `0x4a5cd0` | [`orig_4a5cd0_center_buildings · orig_input`](../src/game/orig_input.cpp#L394) | Name |
| `0x4a5de0` | [`orig_4a5de0_select_next · orig_input`](../src/game/orig_input.cpp#L361) | Name |
| `0x4a5e80` | [`orig_4a5e80_refinery · orig_air`](../src/game/orig_air.cpp#L165) | Name |
| `0x4a5f80` | [`orig_4a5f80_nearest_building · orig_states`](../src/game/orig_states.cpp#L114) | Name |
| `0x4a60e0` | [`orig_4a60e0_free_square · orig_air`](../src/game/orig_air.cpp#L212) | Name |
| `0x4a60e0` | [`orig_4a60e0_square · orig_air`](../src/game/orig_air.cpp#L247) | Name |

## 0x8dxxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x8d4a60` | [`state_c · orig_states`](../src/game/orig_states.cpp#L452) | Site |
| `0x8d4ce0` | [`GameWorld::pickup_crate · world`](../src/game/world.cpp#L4662) | Site |
| `0x8d4ce0` | [`GameWorld::spawn_explosion · world`](../src/game/world.cpp#L4247) | Site |
| `0x8d59e0` | [`orig_8d59e0_survivors · orig_building`](../src/game/orig_building.cpp#L469) | Name |
| `0x8d59e0` | [`orig_49b7f0_update_building · orig_building`](../src/game/orig_building.cpp#L601) | Site |
| `0x8d5ca0` | [`orig_44ef10_bloom · orig_events`](../src/game/orig_events.cpp#L2532) | Site |
| `0x8d5d80` | [`orig_8d5d80_crack_concrete · orig_map`](../src/game/orig_map.cpp#L216) | Name |
| `0x8d5e10` | [`GameWorld::refund_money · world`](../src/game/world.cpp#L2071) | Site |
| `0x8d5fb0` | [`orig_8d5fb0_setup · orig_events`](../src/game/orig_events.cpp#L1516) | Name |
| `0x8d5fb0` | [`orig_8d5fb0_pass1 · orig_map`](../src/game/orig_map.cpp#L76) | Name |
| `0x8d5fb0` | [`orig_8d5fb0_pass2_special · orig_map`](../src/game/orig_map.cpp#L88) | Name |
| `0x8d5fb0` | [`GameWorld::orig_8d5fb0_map_worms · world`](../src/game/world.cpp#L236) | Name |
| `0x8d5fb0` | [`GameWorld::orig_8d5fb0_place_player · world`](../src/game/world.cpp#L2903) | Name |
| `0x8d5fb0` | [`init_record · orig_ai`](../src/game/orig_ai.cpp#L555) | Site |
| `0x8d5fb0` | [`rebuild_derived · orig_events`](../src/game/orig_events.cpp#L1488) | Site |
| `0x8d5fb0` | [`GameWorld::create_map_objects · world`](../src/game/world.cpp#L163) | Site |
| `0x8d5fb0` | [`GameWorld::load_multiplayer · world`](../src/game/world.cpp#L781) | Site |
| `0x8d5fb0` | [`GameWorld::load_skirmish · world`](../src/game/world.cpp#L494) | Site |
| `0x8d5fb0` | [`draw_map_concrete · world`](../src/game/world.cpp#L32) | Site |
| `0x8d5fb0` | [`map_bloom_timer · world`](../src/game/world.cpp#L42) | Site |
| `0x8d76d0` | [`orig_8d76d0_speed_pct · orig_production`](../src/game/orig_production.cpp#L60) | Name |
| `0x8d9e20` | [`orig_8d9e20_can_use · orig_move`](../src/game/orig_move.cpp#L133) | Name |
| `0x8d9e20` | [`orig_8d9e20_can_unit_use_square · orig_path`](../src/game/orig_path.cpp#L65) | Name |
| `0x8da5b0` | [`orig_8da5b0_cursor_square_usable · orig_path`](../src/game/orig_path.cpp#L230) | Name |
| `0x8daa40` | [`orig_8daa40_free_slot · orig_air`](../src/game/orig_air.cpp#L735) | Name |
| `0x8daac0` | [`orig_8daac0_check_auto_berserk · orig_ai`](../src/game/orig_ai.cpp#L1687) | Name |
| `0x8dc0e0` | [`orig_8dc0e0_cursor_hook · orig_input`](../src/game/orig_input.cpp#L454) | Name |
| `0x8dc400` | [`orig_8dc400_unit_speed · orig_production`](../src/game/orig_production.cpp#L115) | Name |
| `0x8dc460` | [`orig_8dc460_bldg_speed · orig_production`](../src/game/orig_production.cpp#L110) | Name |
| `0x8dc4b0` | [`orig_8dc4b0_unit_cost · orig_production`](../src/game/orig_production.cpp#L120) | Name |
| `0x8dc520` | [`orig_8dc520_bldg_cost · orig_production`](../src/game/orig_production.cpp#L127) | Name |
| `0x8dc590` | [`orig_8dc590_unload · orig_air`](../src/game/orig_air.cpp#L1265) | Name |
| `0x8dc590` | [`orig_497b90_tail · orig_air`](../src/game/orig_air.cpp#L1241) | Site |
| `0x8dc920` | [`orig_8dc920_any_selected_armed_not_eng_sab · orig_input`](../src/game/orig_input.cpp#L214) | Name |
| `0x8dc980` | [`orig_8dc980_cursor · orig_input`](../src/game/orig_input.cpp#L459) | Name |
| `0x8dc980` | [`orig_8dc980_held_keys_frame · orig_input`](../src/game/orig_input.cpp#L1215) | Name |
| `0x8dc980` | [`orig_8dc980_hotkey · orig_input`](../src/game/orig_input.cpp#L1159) | Name |
| `0x8dc980` | [`orig_8dc980_left_press · orig_input`](../src/game/orig_input.cpp#L842) | Name |
| `0x8dc980` | [`orig_8dc980_left_release · orig_input`](../src/game/orig_input.cpp#L1054) | Name |
| `0x8dc980` | [`orig_8dc980_radar_drag_frame · orig_input`](../src/game/orig_input.cpp#L740) | Name |
| `0x8dc980` | [`orig_8dc980_right_press · orig_input`](../src/game/orig_input.cpp#L770) | Name |
| `0x8dc980` | [`orig_8dc980_scroll_frame · orig_input`](../src/game/orig_input.cpp#L653) | Name |
| `0x8dc980` | [`orig_8dc980_sidebar_frame · orig_input`](../src/game/orig_input.cpp#L721) | Name |
| `0x8dc980` | [`ready_special · orig_input`](../src/game/orig_input.cpp#L88) | Site |

## 0x8exxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x8e1ad0` | [`orig_8e1ad0_radar_terrain · orig_render`](../src/game/orig_render.cpp#L764) | Name |
| `0x8e2b90` | [`match_end · orig_events`](../src/game/orig_events.cpp#L1467) | Site |
| `0x8e3420` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8e3420` | [`orig_8e51e0_execute · orig_events`](../src/game/orig_events.cpp#L3960) | Site |
| `0x8e51e0` | [`orig_8e51e0_execute · orig_events`](../src/game/orig_events.cpp#L3960) | Name |
| `0x8e51e0` | [`save_bldg_sel · orig_events`](../src/game/orig_events.cpp#L2087) | Site |
| `0x8e51e0` | [`save_unit_sel · orig_events`](../src/game/orig_events.cpp#L2080) | Site |
| `0x8e5da0` | [`orig_8e5da0_run · orig_events`](../src/game/orig_events.cpp#L1947) | Name |
| `0x8e6290` | [`orig_8e6290_step · orig_events`](../src/game/orig_events.cpp#L4183) | Name |
| `0x8e7170` | [`orig_8e7170_run_block · orig_events`](../src/game/orig_events.cpp#L1993) | Name |
| `0x8e71a0` | [`orig_8e71a0_hook · orig_events`](../src/game/orig_events.cpp#L2022) | Name |
| `0x8e7700` | [`orig_8e7700_var_set · orig_events`](../src/game/orig_events.cpp#L1404) | Name |
| `0x8e79f0` | [`parse_condition_28 · mission`](../src/assets/mission.cpp#L51) | Site |
| `0x8e7a40` | [`parse_condition_28 · mission`](../src/assets/mission.cpp#L51) | Site |
| `0x8e8200` | [`orig_8e8200_cond27 · orig_production`](../src/game/orig_production.cpp#L492) | Name |
| `0x8e8280` | [`orig_8e8280_cond28 · orig_production`](../src/game/orig_production.cpp#L505) | Name |
| `0x8e8d40` | [`eval_condition · orig_events`](../src/game/orig_events.cpp#L1669) | Site |
| `0x8e8d70` | [`orig_8e8d70_add_delivery · orig_air`](../src/game/orig_air.cpp#L1364) | Name |
| `0x8e9070` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8e9170` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8e9b30` | [`ev18_add_units · orig_events`](../src/game/orig_events.cpp#L2098) | Site |
| `0x8e9dc0` | [`spread · orig_events`](../src/game/orig_events.cpp#L2216) | Site |
| `0x8e9fd0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8e9fd0` | [`ev23_add_unit · orig_events`](../src/game/orig_events.cpp#L2118) | Site |
| `0x8ea3d0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ea3d0` | [`ev25_bullet · orig_events`](../src/game/orig_events.cpp#L2279) | Site |
| `0x8ea3d0` | [`spread · orig_events`](../src/game/orig_events.cpp#L2216) | Site |
| `0x8ea5f0` | [`ev26_explosion · orig_events`](../src/game/orig_events.cpp#L2293) | Site |
| `0x8ea8c0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8eaa40` | [`orig_8eaa40_spice · orig_events`](../src/game/orig_events.cpp#L2567) | Name |
| `0x8eaa40` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8eaa40` | [`set_spice · orig_events`](../src/game/orig_events.cpp#L2522) | Site |
| `0x8eb700` | [`orig_8eb700_change_tile · orig_map`](../src/game/orig_map.cpp#L293) | Name |
| `0x8eb700` | [`change_tile_full · orig_events`](../src/game/orig_events.cpp#L2330) | Site |
| `0x8eb700` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8eb700` | [`ev32_change_tiles · orig_events`](../src/game/orig_events.cpp#L2402) | Site |
| `0x8ebef0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ebef0` | [`ev33_transform_tiles · orig_events`](../src/game/orig_events.cpp#L2634) | Site |
| `0x8ec670` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ec670` | [`ev34_dead_building · orig_events`](../src/game/orig_events.cpp#L2424) | Site |
| `0x8ec720` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ec720` | [`ev35_bullet_at · orig_events`](../src/game/orig_events.cpp#L2660) | Site |
| `0x8ecba0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ecd00` | [`ev41_upgrade_level · orig_events`](../src/game/orig_events.cpp#L2439) | Site |
| `0x8ecdf0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed090` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed0f0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed1a0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed230` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed2c0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed2f0` | [`ev39_carryall_to · orig_events`](../src/game/orig_events.cpp#L2687) | Site |
| `0x8ed5c0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed630` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed6e0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed6e0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed720` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed720` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed790` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed790` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ed820` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8ed9e0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eda50` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8edbd0` | [`dispatch_9c · orig_events`](../src/game/orig_events.cpp#L2869) | Site |
| `0x8ee1f0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ee340` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ee680` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ee700` | [`dispatch_9c · orig_events`](../src/game/orig_events.cpp#L2869) | Site |
| `0x8eead0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eed80` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eedc0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eee30` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eeef0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8eefd0` | [`dispatch_9b · orig_events`](../src/game/orig_events.cpp#L3128) | Site |
| `0x8ef580` | [`pick_type · orig_events`](../src/game/orig_events.cpp#L2794) | Site |

## 0x8fxxxx

| Entry point | Source definition and module | Evidence |
| --- | --- | --- |
| `0x8f0ec0` | [`orig_8f0ec0_expr · orig_events`](../src/game/orig_events.cpp#L1303) | Name |
| `0x8f1510` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f1580` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f15e0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f1670` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f16d0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f1760` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8f1900` | [`orig_8f1900_area · orig_events`](../src/game/orig_events.cpp#L465) | Name |
| `0x8f1ab0` | [`orig_8f1ab0_combine · orig_events`](../src/game/orig_events.cpp#L490) | Name |
| `0x8f4120` | [`orig_8f4120_square · orig_events`](../src/game/orig_events.cpp#L1015) | Name |
| `0x8fb240` | [`orig_8fb240_rect · orig_events`](../src/game/orig_events.cpp#L1269) | Name |
| `0x8fb3f0` | [`orig_8fb3f0_op · orig_events`](../src/game/orig_events.cpp#L1414) | Name |
| `0x8fb750` | [`orig_8fb750_bit · orig_events`](../src/game/orig_events.cpp#L2206) | Name |
| `0x8fb7a0` | [`orig_8fb7a0_raw_op · orig_events`](../src/game/orig_events.cpp#L2184) | Name |
| `0x8fb7a0` | [`orig_8fb3f0_op · orig_events`](../src/game/orig_events.cpp#L1414) | Site |
| `0x8fbef0` | [`orig_8fbef0_raw_read · orig_events`](../src/game/orig_events.cpp#L2199) | Name |
| `0x8fc030` | [`orig_8fc030_dist · orig_events`](../src/game/orig_events.cpp#L521) | Name |
| `0x8fc080` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8fc080` | [`restore_unit_sel · orig_events`](../src/game/orig_events.cpp#L2062) | Site |
| `0x8fc0c0` | [`dispatch · orig_events`](../src/game/orig_events.cpp#L3476) | Site |
| `0x8fc0c0` | [`restore_bldg_sel · orig_events`](../src/game/orig_events.cpp#L2071) | Site |
| `0x8fcb60` | [`GameWorld::can_deploy_mcv · world`](../src/game/world.cpp#L2249) | Source note |
| `0x8fcd20` | [`orig_8fcd20_key_hook · orig_input`](../src/game/orig_input.cpp#L447) | Name |
