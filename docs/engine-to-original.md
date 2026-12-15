# C++ → original addresses

392 original entry points · 523 C++ functions reviewed · 448 with address links

Look up a function name or a module. **Direct** includes name, port log and source note links. **Site** lists entry points inferred from the archived state and random-number audit, including overlaps with Direct. Counts in the final column describe retained audit records. A dash means this index has no evidence of that type.

[How to read the evidence](research.md) · [Look up an address](original-to-engine.md)

[mission](#mission) · [orig_ai](#orig_ai) · [orig_air](#orig_air) · [orig_building](#orig_building) · [orig_combat](#orig_combat) · [orig_events](#orig_events) · [orig_input](#orig_input) · [orig_map](#orig_map) · [orig_move](#orig_move) · [orig_orders](#orig_orders) · [orig_path](#orig_path) · [orig_production](#orig_production) · [orig_render](#orig_render) · [orig_states](#orig_states) · [ui_screens](#ui_screens) · [world](#world)

## mission

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`parse_condition_28`](../src/assets/mission.cpp#L51) | — | `0x8e79f0`, `0x8e7a40` | bridge 14, orig 2 |
| [`parse_event_72`](../src/assets/mission.cpp#L82) | — | — | bridge 16 |
| [`orig_41af50_cai_defaults`](../src/assets/mission.cpp#L175) | `0x41af50` | — | — |
| [`decode_cai_fields`](../src/assets/mission.cpp#L225) | — | — | bridge 50 |
| [`MissionState::add_building_skirt`](../src/assets/mission.cpp#L356) | — | `0x44f1b0` | orig 1 |
| [`MissionState::smooth_spice`](../src/assets/mission.cpp#L382) | — | — | orig 2 |
| [`MissionState::load_mission`](../src/assets/mission.cpp#L440) | — | — | bridge 61, mirror 4, present 41 |
| [`MissionState::load_practice_ai`](../src/assets/mission.cpp#L899) | — | — | bridge 1 |

## orig_ai

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`clear_units`](../src/game/orig_ai.cpp#L383) | — | `0x41cdb0` | orig 1 |
| [`orig_46be50_base_rect`](../src/game/orig_ai.cpp#L412) | `0x46be50` | — | — |
| [`get_selected`](../src/game/orig_ai.cpp#L499) | — | `0x41c3e0`, `0x41cdb0`, `0x41d070`, `0x421fa0` | orig 3 |
| [`reset_selected`](../src/game/orig_ai.cpp#L512) | — | `0x41c3e0`, `0x41cdb0`, `0x41d070`, `0x421fa0` | orig 2 |
| [`init_record`](../src/game/orig_ai.cpp#L555) | — | `0x8d5fb0` | orig 2 |
| [`orig_41e920_initial_buildings`](../src/game/orig_ai.cpp#L567) | `0x41e920` | `0x41e920` | orig 9 |
| [`orig_41b250_activate_ai`](../src/game/orig_ai.cpp#L594) | `0x41b250` | `0x41b250`, `0x41c3e0`, `0x41ca60`, `0x46e3f0` | orig 43 |
| [`orig_423020_can_deploy_mcv_here`](../src/game/orig_ai.cpp#L705) | `0x423020` | — | — |
| [`orig_423220_place_to_move`](../src/game/orig_ai.cpp#L719) | `0x423220` | — | — |
| [`orig_423100_kick`](../src/game/orig_ai.cpp#L751) | `0x423100` | `0x423100` | orig 1 |
| [`orig_422ec0_deal_with_mcv`](../src/game/orig_ai.cpp#L772) | `0x422ec0` | `0x422ec0` | orig 6 |
| [`orig_422140_do_mcvs`](../src/game/orig_ai.cpp#L804) | `0x422140` | `0x422140` | orig 1 |
| [`orig_41bf00_do_repairs`](../src/game/orig_ai.cpp#L824) | `0x41bf00` | — | — |
| [`orig_421fa0_monitor_harvesters`](../src/game/orig_ai.cpp#L846) | `0x421fa0` | `0x421fa0` | orig 1 |
| [`orig_41bea0_should_build_now`](../src/game/orig_ai.cpp#L887) | `0x41bea0` | `0x41bea0` | orig 2 |
| [`orig_4430d0_can_unit_be_built`](../src/game/orig_ai.cpp#L897) | `0x4430d0` | — | — |
| [`orig_41b850_can_build_unit`](../src/game/orig_ai.cpp#L919) | `0x41b850` | — | — |
| [`orig_420350_should_build_unit`](../src/game/orig_ai.cpp#L927) | `0x420350` | — | — |
| [`orig_41b910_score`](../src/game/orig_ai.cpp#L936) | `0x41b910` | — | — |
| [`orig_41b910_find_best_unit`](../src/game/orig_ai.cpp#L959) | `0x41b910` | `0x41b910` | orig 3 |
| [`orig_442c20_exit_free`](../src/game/orig_ai.cpp#L1009) | `0x442c20` | — | — |
| [`orig_41bfe0_do_build_units`](../src/game/orig_ai.cpp#L1015) | `0x41bfe0` | — | — |
| [`orig_422c20_do_overrides`](../src/game/orig_ai.cpp#L1027) | `0x422c20` | `0x422c20` | orig 8 |
| [`orig_41eab0_monitor_buildings`](../src/game/orig_ai.cpp#L1101) | `0x41eab0` | `0x41eab0` | orig 3 |
| [`orig_4203d0_build_carryalls`](../src/game/orig_ai.cpp#L1137) | `0x4203d0` | — | — |
| [`orig_421000_can_place_building`](../src/game/orig_ai.cpp#L1234) | `0x421000` | — | — |
| [`find_random_position`](../src/game/orig_ai.cpp#L1280) | — | `0x420e90` | orig 2 |
| [`place_ready`](../src/game/orig_ai.cpp#L1421) | `0x41ef30` | `0x41ef30` | orig 15 |
| [`give_up_if_idle`](../src/game/orig_ai.cpp#L1497) | — | `0x41f5c0` | orig 5 |
| [`orig_41ebc0_rebuild`](../src/game/orig_ai.cpp#L1520) | `0x41ebc0` | `0x41ebc0`, `0x41f560` | orig 18 |
| [`orig_421c40_upgrade`](../src/game/orig_ai.cpp#L1611) | `0x421c40` | — | — |
| [`orig_421e50_should_buy`](../src/game/orig_ai.cpp#L1629) | `0x421e50` | `0x421e50` | orig 1 |
| [`orig_421cf0_starport`](../src/game/orig_ai.cpp#L1650) | `0x421cf0` | `0x421cf0`, `0x45a2b0` | orig 2 |
| [`orig_8daac0_check_auto_berserk`](../src/game/orig_ai.cpp#L1687) | `0x8daac0` | `0x8daac0` | orig 6 |
| [`orig_41bdb0_get_best_unit`](../src/game/orig_ai.cpp#L1725) | `0x41bdb0` | — | — |
| [`rw8`](../src/game/orig_ai.cpp#L1777) | — | — | bridge 2 |
| [`rw32`](../src/game/orig_ai.cpp#L1785) | — | — | bridge 2 |
| [`rw16`](../src/game/orig_ai.cpp#L1791) | — | — | bridge 3 |
| [`set_unit_target`](../src/game/orig_ai.cpp#L1863) | — | — | bridge 2 |
| [`select_unit`](../src/game/orig_ai.cpp#L1904) | — | `0x41cd50` | orig 1 |
| [`selected_group`](../src/game/orig_ai.cpp#L1912) | — | `0x41cce0` | orig 1 |
| [`orig_41cb70_unit_strength`](../src/game/orig_ai.cpp#L1929) | `0x41cb70` | — | — |
| [`orig_41c340_group_strength`](../src/game/orig_ai.cpp#L1940) | `0x41c340` | — | — |
| [`orig_41ca60_splinter`](../src/game/orig_ai.cpp#L1948) | `0x41ca60` | `0x41ca60` | orig 7 |
| [`check_target`](../src/game/orig_ai.cpp#L1998) | — | `0x4237a0` | orig 1 |
| [`merge_groups`](../src/game/orig_ai.cpp#L2029) | — | `0x421710` | orig 2 |
| [`best_base_position`](../src/game/orig_ai.cpp#L2100) | — | `0x41e180` | orig 2 |
| [`send_group_to_point`](../src/game/orig_ai.cpp#L2121) | — | `0x41e3c0` | orig 2 |
| [`set_group_to_guard`](../src/game/orig_ai.cpp#L2130) | — | `0x41fea0` | orig 1 |
| [`return_to_base`](../src/game/orig_ai.cpp#L2186) | — | `0x41e340` | orig 5 |
| [`commence`](../src/game/orig_ai.cpp#L2200) | — | `0x41e180`, `0x41e3c0`, `0x41fc80`, `0x420700` | orig 9 |
| [`find_group_for_delivery`](../src/game/orig_ai.cpp#L2259) | — | `0x420480` | orig 5 |
| [`orig_420480_find_group_for_delivery`](../src/game/orig_ai.cpp#L2280) | `0x420480` | — | — |
| [`orig_497b90_delivery_done`](../src/game/orig_ai.cpp#L2284) | `0x497b90` | `0x497e1a` | orig 2 |
| [`do_unit_facings`](../src/game/orig_ai.cpp#L2297) | — | `0x420c85` | orig 3 |
| [`orig_41c3e0_group_new_units`](../src/game/orig_ai.cpp#L2319) | `0x41c3e0` | `0x41c3e0`, `0x422900`, `0x422a80`, `0x49deb0` | orig 59 |
| [`get_best_building`](../src/game/orig_ai.cpp#L2526) | — | `0x41bbb0` | orig 1 |
| [`attack_best_building`](../src/game/orig_ai.cpp#L2567) | — | `0x41fee0` | orig 15 |
| [`attack_best_unit`](../src/game/orig_ai.cpp#L2600) | — | `0x420970` | orig 7 |
| [`enemy_base_waypoint`](../src/game/orig_ai.cpp#L2619) | — | `0x420b20` | orig 1 |
| [`send_some_to_attack_bldg`](../src/game/orig_ai.cpp#L2666) | — | `0x423440` | orig 1 |
| [`attack_object`](../src/game/orig_ai.cpp#L2727) | — | `0x420010` | orig 2 |
| [`orig_41f670_stop_start`](../src/game/orig_ai.cpp#L2769) | `0x41f670` | `0x41f670` | orig 10 |
| [`orig_41ce50_recalc_side_to_attack`](../src/game/orig_ai.cpp#L2911) | `0x41ce50` | `0x41ce50` | orig 1 |
| [`orig_41cdf0_best_side_to_attack`](../src/game/orig_ai.cpp#L2955) | `0x41cdf0` | `0x41cdf0` | orig 3 |
| [`to_task_e`](../src/game/orig_ai.cpp#L2978) | — | `0x41d070` | orig 7 |
| [`task_0f`](../src/game/orig_ai.cpp#L2990) | — | `0x41d070` | orig 14 |
| [`orig_41d070_monitor_groups`](../src/game/orig_ai.cpp#L3113) | `0x41d070` | `0x41ca60`, `0x41cdf0`, `0x41d070`, `0x41e340`, `0x41fee0`, `0x420970` | bridge 1, orig 41 |
| [`orig_41e420_morale_check`](../src/game/orig_ai.cpp#L3373) | `0x41e420` | — | — |
| [`orig_41c920_timer`](../src/game/orig_ai.cpp#L3384) | `0x41c920` | — | — |
| [`orig_41c920_do_attack_buildings`](../src/game/orig_ai.cpp#L3392) | `0x41c920` | `0x41c920` | orig 4 |
| [`orig_420500_do_attack_approachers`](../src/game/orig_ai.cpp#L3417) | `0x420500` | `0x420500` | orig 4 |
| [`orig_41c070_do_protection`](../src/game/orig_ai.cpp#L3440) | `0x41c070` | `0x41c070`, `0x41ca60` | orig 12 |
| [`orig_41c270_do_defence`](../src/game/orig_ai.cpp#L3488) | `0x41c270` | `0x41c270` | orig 1 |
| [`orig_4214a0_do_defend_checks`](../src/game/orig_ai.cpp#L3510) | `0x4214a0` | `0x41ca60`, `0x4214a0` | orig 5 |
| [`orig_41e650_do_repair_units`](../src/game/orig_ai.cpp#L3560) | `0x41e650` | `0x41e650`, `0x41e716` | orig 7 |
| [`get_best_target`](../src/game/orig_ai.cpp#L3629) | — | `0x422800` | orig 2 |
| [`orig_422270_do_special_weapons`](../src/game/orig_ai.cpp#L3653) | `0x422270` | `0x422270` | orig 16 |
| [`orig_4235e0_take_over`](../src/game/orig_ai.cpp#L3749) | `0x4235e0` | `0x4235e0` | orig 12 |
| [`orig_41b610_do_ai`](../src/game/orig_ai.cpp#L3790) | `0x41b610` | `0x41b610` | mirror 1, orig 8 |
| [`orig_46e3f0_base_position`](../src/game/orig_ai.cpp#L3856) | `0x46e3f0` | — | — |

## orig_air

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`enter_dying`](../src/game/orig_air.cpp#L45) | — | `0x45593e` | bridge 3, orig 6 |
| [`orig_4a5e80_refinery`](../src/game/orig_air.cpp#L165) | `0x4a5e80` | `0x4a5e80` | orig 2 |
| [`orig_421800_dist2`](../src/game/orig_air.cpp#L202) | `0x421800` | — | — |
| [`orig_4a60e0_free_square`](../src/game/orig_air.cpp#L212) | `0x4a60e0` | — | — |
| [`orig_4a60e0_square`](../src/game/orig_air.cpp#L247) | `0x4a60e0` | — | — |
| [`orig_49e6b0_edge`](../src/game/orig_air.cpp#L266) | `0x49e6b0` | — | — |
| [`orig_45593e_carryall_counters`](../src/game/orig_air.cpp#L289) | `0x45593e` | `0x45593e` | orig 4 |
| [`orig_455870_add_unit`](../src/game/orig_air.cpp#L300) | `0x455870`, `0x45593e` | `0x45593e` | bridge 12, mirror 1, orig 86 |
| [`orig_4954b0_turn`](../src/game/orig_air.cpp#L473) | `0x4954b0` | `0x4954b0` | orig 4 |
| [`orig_494fd0_move_air`](../src/game/orig_air.cpp#L498) | `0x494fd0` | `0x494fd0`, `0x4954a0` | orig 23 |
| [`orig_494cd0_death_hand`](../src/game/orig_air.cpp#L629) | `0x494cd0` | `0x456a30`, `0x494cd0` | orig 14 |
| [`orig_46ce70_nearest`](../src/game/orig_air.cpp#L705) | `0x46ce70` | — | — |
| [`orig_46ce00_job`](../src/game/orig_air.cpp#L719) | `0x46ce00` | — | — |
| [`orig_8daa40_free_slot`](../src/game/orig_air.cpp#L735) | `0x8daa40` | — | — |
| [`orig_46cd00_add_to_queue`](../src/game/orig_air.cpp#L747) | `0x46cd00` | `0x46cd00` | orig 12 |
| [`orig_46d180_update_queue`](../src/game/orig_air.cpp#L770) | `0x46d180` | `0x46d180` | orig 7 |
| [`orig_49cde0_air_part`](../src/game/orig_air.cpp#L808) | `0x49cde0` | `0x49cde0` | orig 3 |
| [`orig_458e90_on_removed`](../src/game/orig_air.cpp#L838) | `0x458e90` | `0x458e90` | orig 2 |
| [`orig_497b90_state2_carrier`](../src/game/orig_air.cpp#L850) | `0x497b90` | `0x497b90`, `0x497e1a` | bridge 1, orig 15 |
| [`state7_air`](../src/game/orig_air.cpp#L910) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 2 |
| [`state15`](../src/game/orig_air.cpp#L947) | `0x497b90` | `0x46eaf0`, `0x497b90`, `0x497e1a`, `0x49886b` | bridge 2, orig 24 |
| [`orig_dispatch_air_state`](../src/game/orig_air.cpp#L1072) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 40 |
| [`orig_497b90_state11_air`](../src/game/orig_air.cpp#L1231) | `0x497b90` | — | — |
| [`orig_497b90_tail`](../src/game/orig_air.cpp#L1241) | `0x497b90` | `0x493eb0`, `0x494260`, `0x494cd0`, `0x494fd0`, `0x4954b0`, `0x495560`, `0x497b90`, `0x497e1a`, `0x8dc590` | orig 10 |
| [`orig_8dc590_unload`](../src/game/orig_air.cpp#L1265) | `0x8dc590` | `0x8dc590` | bridge 1, orig 17 |
| [`orig_8e8d70_add_delivery`](../src/game/orig_air.cpp#L1364) | `0x8e8d70` | `0x8e8d70` | bridge 1, orig 12 |
| [`orig_4563ef_free_harvester`](../src/game/orig_air.cpp#L1387) | `0x4563ef` | `0x4563ef` | bridge 1, orig 10 |
| [`orig_46eac0_refund`](../src/game/orig_air.cpp#L1405) | `0x46eac0` | `0x46eaf0` | orig 1 |
| [`orig_457140_starport_purchase`](../src/game/orig_air.cpp#L1423) | `0x457140` | `0x457140` | bridge 1, orig 14 |
| [`orig_46dc8e_cancel_frigate_deliveries`](../src/game/orig_air.cpp#L1459) | `0x46dc8e` | `0x46dc8e` | orig 1 |
| [`orig_46def0_deliveries`](../src/game/orig_air.cpp#L1465) | `0x46def0` | `0x46def0` | bridge 2, orig 24, present 2 |
| [`orig_46cf10_airstrike_origin`](../src/game/orig_air.cpp#L1561) | `0x46cf10` | — | — |
| [`orig_49e770_airstrike`](../src/game/orig_air.cpp#L1617) | `0x49e770` | `0x49e770` | orig 9 |
| [`orig_49e860_death_hand`](../src/game/orig_air.cpp#L1638) | `0x49e860` | `0x49e860` | orig 5 |
| [`orig_44d500_thumper`](../src/game/orig_air.cpp#L1666) | `0x44d500` | — | — |
| [`orig_44d630_unit`](../src/game/orig_air.cpp#L1689) | `0x44d630` | — | — |
| [`orig_45d730_worm_trail`](../src/game/orig_air.cpp#L1712) | `0x45d730` | — | orig 6 |

## orig_building

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`set_bstate`](../src/game/orig_building.cpp#L37) | — | `0x49e120` | orig 1 |
| [`sync_mirror`](../src/game/orig_building.cpp#L43) | — | `0x4563ef`, `0x456ee0` | orig 1 |
| [`orig_46e740_next_of_group`](../src/game/orig_building.cpp#L58) | `0x46e740` | — | — |
| [`set_flags28`](../src/game/orig_building.cpp#L81) | — | — | bridge 6 |
| [`orig_44b1f0_set_primary`](../src/game/orig_building.cpp#L144) | `0x44b1f0` | `0x44b1f0` | orig 4 |
| [`orig_46d9a0_remove_primary`](../src/game/orig_building.cpp#L166) | `0x46d9a0` | `0x46d9a0` | orig 2 |
| [`init_extent_bytes`](../src/game/orig_building.cpp#L193) | — | `0x4563ef` | orig 5 |
| [`orig_44dbd0_take_over_units`](../src/game/orig_building.cpp#L214) | `0x44dbd0` | `0x44dbd0` | bridge 1, orig 1 |
| [`orig_4563ef_init`](../src/game/orig_building.cpp#L241) | `0x4563ef` | `0x4563ef` | bridge 5, orig 21 |
| [`orig_init_untracked`](../src/game/orig_building.cpp#L293) | — | `0x4563ef` | bridge 1, orig 11 |
| [`orig_456ee0_sell`](../src/game/orig_building.cpp#L344) | `0x456ee0` | `0x456ee0` | orig 9 |
| [`orig_49ca10_kill_building`](../src/game/orig_building.cpp#L374) | `0x49ca10` | `0x456a30`, `0x49ca10` | bridge 1, orig 20 |
| [`orig_4979a0_walk_out`](../src/game/orig_building.cpp#L445) | `0x4979a0` | `0x4979a0` | orig 1 |
| [`orig_8d59e0_survivors`](../src/game/orig_building.cpp#L469) | `0x8d59e0` | `0x8d59e0` | orig 2 |
| [`orig_4975d0`](../src/game/orig_building.cpp#L548) | `0x4975d0` | — | — |
| [`orig_4976b0`](../src/game/orig_building.cpp#L564) | `0x4976b0` | — | — |
| [`orig_497090`](../src/game/orig_building.cpp#L588) | `0x497090` | — | — |
| [`orig_49b7f0_update_building`](../src/game/orig_building.cpp#L601) | `0x49b7f0` | `0x44b1d0`, `0x49b7f0`, `0x49d2e0`, `0x8d59e0` | orig 19 |
| [`orig_44f2f0_remove_skirt`](../src/game/orig_building.cpp#L743) | `0x44f2f0` | `0x44f2f0` | orig 3 |
| [`orig_458e90_building_removed`](../src/game/orig_building.cpp#L761) | `0x458e90` | `0x458e90`, `0x46c7b0` | bridge 6, orig 2 |
| [`orig_46d6d0_capture`](../src/game/orig_building.cpp#L815) | `0x46d6d0` | `0x46c790`, `0x46d6d0` | bridge 7, orig 14 |
| [`orig_44a9f0_do_repairs`](../src/game/orig_building.cpp#L909) | `0x44a9f0` | `0x44a9f0` | orig 5 |

## orig_combat

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`set_target`](../src/game/orig_combat.cpp#L290) | — | — | bridge 2 |
| [`clear_target`](../src/game/orig_combat.cpp#L294) | — | — | bridge 2 |
| [`orig_4970f0_in_range`](../src/game/orig_combat.cpp#L318) | `0x4970f0` | — | — |
| [`orig_497270_can_unit_attack_tile`](../src/game/orig_combat.cpp#L345) | `0x497270` | — | — |
| [`orig_497140_can_bldg_attack_tile`](../src/game/orig_combat.cpp#L355) | `0x497140` | — | — |
| [`orig_497390_closest_bldg_tile`](../src/game/orig_combat.cpp#L366) | `0x497390` | — | — |
| [`orig_45dfe0_dir`](../src/game/orig_combat.cpp#L391) | `0x45dfe0` | — | — |
| [`orig_49f5f0_is_cloaked`](../src/game/orig_combat.cpp#L406) | `0x49f5f0` | — | — |
| [`orig_49f580_cloak`](../src/game/orig_combat.cpp#L413) | `0x49f580` | `0x49f580` | orig 3 |
| [`orig_49f5c0_uncloak`](../src/game/orig_combat.cpp#L422) | `0x49f5c0` | `0x49f5c0` | orig 2 |
| [`orig_49f750_detect`](../src/game/orig_combat.cpp#L435) | `0x49f750` | — | — |
| [`orig_49f610_update_cloak`](../src/game/orig_combat.cpp#L460) | `0x49f610` | `0x49f610` | orig 2 |
| [`orig_455480_uncloak_remaining`](../src/game/orig_combat.cpp#L493) | `0x455480` | — | — |
| [`orig_4a4900_enemy_unit_in_range`](../src/game/orig_combat.cpp#L526) | `0x4a4900` | — | bridge 3, local 12 |
| [`orig_4a4fd0_enemy_bldg_in_range`](../src/game/orig_combat.cpp#L663) | `0x4a4fd0` | — | bridge 1, local 4 |
| [`reveal_shooter`](../src/game/orig_combat.cpp#L723) | — | `0x495b90` | bridge 1, orig 1 |
| [`orig_495b90_shoot_target`](../src/game/orig_combat.cpp#L747) | `0x495b90` | `0x495b90` | orig 4, present 1 |
| [`orig_496480_fire_or_scan`](../src/game/orig_combat.cpp#L806) | `0x496480` | — | — |
| [`orig_496480_fire_or_scan_bridged`](../src/game/orig_combat.cpp#L859) | `0x496480` | — | bridge 4 |
| [`orig_494210_idle_turret`](../src/game/orig_combat.cpp#L873) | `0x494210` | `0x494210` | orig 2 |
| [`orig_496b00_attack_unit`](../src/game/orig_combat.cpp#L893) | `0x496b00` | `0x496b00` | orig 4 |
| [`orig_496d10_attack_building`](../src/game/orig_combat.cpp#L931) | `0x496d10` | `0x496d10`, `0x497550` | orig 11 |
| [`orig_496ff0_attack_tile`](../src/game/orig_combat.cpp#L1005) | `0x496ff0` | — | — |
| [`orig_497b90_header`](../src/game/orig_combat.cpp#L1021) | `0x497b90` | `0x497b90`, `0x497e1a` | bridge 1, orig 24 |
| [`state2`](../src/game/orig_combat.cpp#L1146) | `0x497b90` | `0x497e1a` | orig 4 |
| [`state3`](../src/game/orig_combat.cpp#L1179) | `0x497b90` | `0x497e1a`, `0x498ce5` | orig 5 |
| [`state45_result`](../src/game/orig_combat.cpp#L1255) | `0x497b90` | `0x497e1a` | orig 1 |
| [`orig_497b90_state11`](../src/game/orig_combat.cpp#L1302) | `0x497b90` | `0x46d6d0`, `0x494260`, `0x494fd0`, `0x495560`, `0x497b90`, `0x497e1a`, `0x499e29`, `0x49d2e0` | bridge 2, orig 5 |
| [`orig_493fd0_turn_bldg_turret`](../src/game/orig_combat.cpp#L1338) | `0x493fd0` | `0x493fd0` | orig 3 |
| [`orig_496030_bldg_shoot`](../src/game/orig_combat.cpp#L1352) | `0x496030` | `0x496030` | orig 1 |
| [`orig_496790_bldg_fire_or_scan`](../src/game/orig_combat.cpp#L1418) | `0x496790` | `0x496790` | bridge 2, orig 1 |
| [`orig_49b7f0_reload_and_target`](../src/game/orig_combat.cpp#L1471) | `0x49b7f0` | `0x49b7f0` | bridge 2, orig 2 |
| [`orig_4a4900_scan`](../src/game/orig_combat.cpp#L1493) | `0x4a4900` | — | — |
| [`orig_496790_bldg`](../src/game/orig_combat.cpp#L1499) | `0x496790` | — | — |
| [`orig_496030_bldg`](../src/game/orig_combat.cpp#L1503) | `0x496030` | — | — |
| [`orig_49d2e0_damage_tiles`](../src/game/orig_combat.cpp#L1511) | `0x49d2e0` | `0x49cde0`, `0x49d2e0`, `0x49d82b` | bridge 4, orig 26, present 4 |
| [`orig_49f8f0_crush`](../src/game/orig_combat.cpp#L1679) | `0x49f8f0` | `0x49f8f0` | bridge 2, orig 5 |
| [`orig_49fa50_crush_test`](../src/game/orig_combat.cpp#L1711) | `0x49fa50` | — | — |

## orig_events

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`set_win`](../src/game/orig_events.cpp#L87) | — | — | bridge 2 |
| [`set_lose`](../src/game/orig_events.cpp#L94) | — | — | bridge 2 |
| [`unit_field_set`](../src/game/orig_events.cpp#L242) | — | `0x46bd40` | bridge 59, orig 2 |
| [`unit_set_byte`](../src/game/orig_events.cpp#L322) | — | — | bridge 1 |
| [`bldg_field_set`](../src/game/orig_events.cpp#L356) | — | — | bridge 25 |
| [`bldg_set_byte`](../src/game/orig_events.cpp#L400) | — | — | bridge 1 |
| [`tile_set_byte`](../src/game/orig_events.cpp#L439) | — | — | bridge 3, mirror 1 |
| [`orig_8f1900_area`](../src/game/orig_events.cpp#L465) | `0x8f1900` | — | — |
| [`orig_8f1ab0_combine`](../src/game/orig_events.cpp#L490) | `0x8f1ab0` | — | — |
| [`orig_8fc030_dist`](../src/game/orig_events.cpp#L521) | `0x8fc030` | — | — |
| [`orig_44dac0_concrete_count`](../src/game/orig_events.cpp#L607) | `0x44dac0` | `0x44dac0` | orig 1 |
| [`orig_8f4120_square`](../src/game/orig_events.cpp#L1015) | `0x8f4120` | — | — |
| [`orig_8fb240_rect`](../src/game/orig_events.cpp#L1269) | `0x8fb240` | — | — |
| [`orig_8f0ec0_expr`](../src/game/orig_events.cpp#L1303) | `0x8f0ec0` | — | — |
| [`orig_8e7700_var_set`](../src/game/orig_events.cpp#L1404) | `0x8e7700` | `0x8e7700` | bridge 1, orig 2 |
| [`orig_8fb3f0_op`](../src/game/orig_events.cpp#L1414) | `0x8fb3f0` | `0x8fb3f0`, `0x8fb7a0` | orig 1 |
| [`match_end`](../src/game/orig_events.cpp#L1467) | — | `0x8e2b90` | orig 1 |
| [`rebuild_derived`](../src/game/orig_events.cpp#L1488) | — | `0x8d5fb0` | bridge 1, orig 5 |
| [`orig_8d5fb0_setup`](../src/game/orig_events.cpp#L1516) | `0x8d5fb0` | `0x8d5fb0` | bridge 7, orig 4 |
| [`orig_44f770_init_side_checks`](../src/game/orig_events.cpp#L1543) | `0x44f770` | — | — |
| [`orig_455290_side_check`](../src/game/orig_events.cpp#L1547) | `0x455290` | `0x455290` | orig 9 |
| [`eval_condition`](../src/game/orig_events.cpp#L1669) | — | `0x8e8d40` | orig 1 |
| [`orig_8e5da0_run`](../src/game/orig_events.cpp#L1947) | `0x8e5da0` | `0x8e5da0` | bridge 1, orig 2 |
| [`orig_8e7170_run_block`](../src/game/orig_events.cpp#L1993) | `0x8e7170` | — | — |
| [`orig_8e71a0_hook`](../src/game/orig_events.cpp#L2022) | `0x8e71a0` | `0x8e71a0` | bridge 1, orig 1 |
| [`restore_unit_sel`](../src/game/orig_events.cpp#L2062) | — | `0x8fc080` | orig 2 |
| [`restore_bldg_sel`](../src/game/orig_events.cpp#L2071) | — | `0x8fc0c0` | orig 2 |
| [`save_unit_sel`](../src/game/orig_events.cpp#L2080) | — | `0x8e51e0` | orig 2 |
| [`save_bldg_sel`](../src/game/orig_events.cpp#L2087) | — | `0x8e51e0` | orig 2 |
| [`ev18_add_units`](../src/game/orig_events.cpp#L2098) | — | `0x8e9b30` | orig 4 |
| [`ev23_add_unit`](../src/game/orig_events.cpp#L2118) | — | `0x8e9fd0` | orig 7 |
| [`orig_8fb7a0_raw_op`](../src/game/orig_events.cpp#L2184) | `0x8fb7a0` | — | — |
| [`orig_8fbef0_raw_read`](../src/game/orig_events.cpp#L2199) | `0x8fbef0` | — | — |
| [`orig_8fb750_bit`](../src/game/orig_events.cpp#L2206) | `0x8fb750` | — | — |
| [`spread`](../src/game/orig_events.cpp#L2216) | — | `0x8e9dc0`, `0x8ea3d0` | orig 3 |
| [`ev25_bullet`](../src/game/orig_events.cpp#L2279) | — | `0x8ea3d0` | orig 1 |
| [`ev26_explosion`](../src/game/orig_events.cpp#L2293) | — | `0x8ea5f0` | orig 1 |
| [`ev27_crate`](../src/game/orig_events.cpp#L2304) | — | — | bridge 9 |
| [`change_tile_full`](../src/game/orig_events.cpp#L2330) | — | `0x49cde0`, `0x8eb700` | mirror 2, orig 4 |
| [`ev32_change_tiles`](../src/game/orig_events.cpp#L2402) | — | `0x8eb700` | orig 2 |
| [`ev34_dead_building`](../src/game/orig_events.cpp#L2424) | — | `0x8ec670` | bridge 1, orig 3 |
| [`ev41_upgrade_level`](../src/game/orig_events.cpp#L2439) | — | `0x8ecd00` | bridge 1, orig 3 |
| [`orig_49d170_closest`](../src/game/orig_events.cpp#L2486) | `0x49d170` | — | — |
| [`concrete_456210`](../src/game/orig_events.cpp#L2506) | — | `0x456210` | mirror 2, orig 3 |
| [`set_spice`](../src/game/orig_events.cpp#L2522) | — | `0x8eaa40` | mirror 1, orig 1 |
| [`orig_44ef10_bloom`](../src/game/orig_events.cpp#L2532) | `0x44ef10` | `0x44ef10`, `0x8d5ca0` | orig 5 |
| [`orig_8eaa40_spice`](../src/game/orig_events.cpp#L2567) | `0x8eaa40` | `0x8eaa40` | orig 2 |
| [`ev33_transform_tiles`](../src/game/orig_events.cpp#L2634) | — | `0x8ebef0` | orig 2 |
| [`ev35_bullet_at`](../src/game/orig_events.cpp#L2660) | — | `0x8ec720` | orig 1 |
| [`ev39_carryall_to`](../src/game/orig_events.cpp#L2687) | — | `0x8ed2f0` | orig 9 |
| [`pick_type`](../src/game/orig_events.cpp#L2794) | — | `0x8ef580` | orig 1 |
| [`dispatch_9c`](../src/game/orig_events.cpp#L2869) | — | `0x8edbd0`, `0x8ee700` | local 5, orig 4 |
| [`dispatch_9b`](../src/game/orig_events.cpp#L3128) | — | `0x45a2b0`, `0x8ed0f0`, `0x8ed1a0`, `0x8ed230`, `0x8ed630`, `0x8ed6e0`, `0x8ed720`, `0x8ed790`, `0x8ed9e0`, `0x8eda50`, `0x8ee1f0`, `0x8ee340`, `0x8ee680`, `0x8eead0`, `0x8eed80`, `0x8eedc0`, `0x8eee30`, `0x8eeef0`, `0x8eefd0` | bridge 13, mirror 4, orig 21, present 1 |
| [`dispatch`](../src/game/orig_events.cpp#L3476) | — | `0x46be50`, `0x46d2e0`, `0x8e3420`, `0x8e9070`, `0x8e9170`, `0x8e9fd0`, `0x8ea3d0`, `0x8ea8c0`, `0x8eaa40`, `0x8eb700`, `0x8ebef0`, `0x8ec670`, `0x8ec720`, `0x8ecba0`, `0x8ecdf0`, `0x8ed090`, `0x8ed2c0`, `0x8ed5c0`, `0x8ed6e0`, `0x8ed720`, `0x8ed790`, `0x8ed820`, `0x8f1510`, `0x8f1580`, `0x8f15e0`, `0x8f1670`, `0x8f16d0`, `0x8f1760`, `0x8fc080`, `0x8fc0c0` | bridge 5, mirror 1, orig 41, present 7 |
| [`orig_8e51e0_execute`](../src/game/orig_events.cpp#L3960) | `0x8e51e0` | `0x8e3420`, `0x8e51e0` | bridge 2, orig 2 |
| [`orig_8e6290_step`](../src/game/orig_events.cpp#L4183) | `0x8e6290` | `0x455290`, `0x8e6290` | bridge 1, modern 3, orig 11 |

## orig_input

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`ready_special`](../src/game/orig_input.cpp#L88) | — | `0x8dc980` | orig 1 |
| [`set_mouse_mode`](../src/game/orig_input.cpp#L128) | — | — | bridge 3, present 2 |
| [`orig_4a57c0_any_selected_unit`](../src/game/orig_input.cpp#L145) | `0x4a57c0` | — | — |
| [`orig_4a5860_first_selected_turret`](../src/game/orig_input.cpp#L149) | `0x4a5860` | — | — |
| [`orig_4a5830_any_selected_building`](../src/game/orig_input.cpp#L157) | `0x4a5830` | — | — |
| [`orig_4a58b0_any_selected_armed`](../src/game/orig_input.cpp#L161) | `0x4a58b0` | — | — |
| [`orig_4a58f0_any_selected_armed_except`](../src/game/orig_input.cpp#L168) | `0x4a58f0` | — | — |
| [`orig_4a5940_any_selected_not_infantry`](../src/game/orig_input.cpp#L176) | `0x4a5940` | — | — |
| [`orig_4a5980_any_selected_infantry`](../src/game/orig_input.cpp#L183) | `0x4a5980` | — | — |
| [`orig_4a59c0_all_selected_behavior`](../src/game/orig_input.cpp#L190) | `0x4a59c0` | — | — |
| [`orig_4a5a10_any_selected_crusher`](../src/game/orig_input.cpp#L200) | `0x4a5a10` | — | — |
| [`orig_4a57f0_any_selected_behavior`](../src/game/orig_input.cpp#L207) | `0x4a57f0` | — | — |
| [`orig_8dc920_any_selected_armed_not_eng_sab`](../src/game/orig_input.cpp#L214) | `0x8dc920` | — | — |
| [`orig_4a5270_unit_at`](../src/game/orig_input.cpp#L223) | `0x4a5270` | — | — |
| [`orig_4a5640_building_at`](../src/game/orig_input.cpp#L277) | `0x4a5640` | — | — |
| [`orig_4a5790_deselect_all`](../src/game/orig_input.cpp#L295) | `0x4a5790` | — | orig 2 |
| [`orig_4a5a50_select_unit`](../src/game/orig_input.cpp#L299) | `0x4a5a50` | `0x4a5a50` | orig 2 |
| [`orig_4a5ab0_select_building`](../src/game/orig_input.cpp#L310) | `0x4a5ab0` | `0x4a5ab0` | orig 1 |
| [`orig_4a5ae0_box_select`](../src/game/orig_input.cpp#L316) | `0x4a5ae0` | `0x4a5ae0` | orig 1 |
| [`orig_46cb40_select_team`](../src/game/orig_input.cpp#L334) | `0x46cb40` | `0x46cb40` | orig 3 |
| [`orig_44b170_assign_team`](../src/game/orig_input.cpp#L351) | `0x44b170` | — | bridge 2 |
| [`orig_4a5de0_select_next`](../src/game/orig_input.cpp#L361) | `0x4a5de0` | `0x4a5de0` | orig 2 |
| [`orig_4a5c00_center_units`](../src/game/orig_input.cpp#L379) | `0x4a5c00` | — | — |
| [`orig_4a5cd0_center_buildings`](../src/game/orig_input.cpp#L394) | `0x4a5cd0` | — | — |
| [`orig_46cbd0_center_team`](../src/game/orig_input.cpp#L413) | `0x46cbd0` | — | — |
| [`orig_49f240_selection_voice`](../src/game/orig_input.cpp#L422) | `0x49f240` | — | — |
| [`orig_8fcd20_key_hook`](../src/game/orig_input.cpp#L447) | `0x8fcd20` | — | — |
| [`orig_8dc0e0_cursor_hook`](../src/game/orig_input.cpp#L454) | `0x8dc0e0` | — | — |
| [`orig_8dc980_cursor`](../src/game/orig_input.cpp#L459) | `0x8dc980` | — | — |
| [`orig_8dc980_scroll_frame`](../src/game/orig_input.cpp#L653) | `0x8dc980` | — | — |
| [`orig_8dc980_sidebar_frame`](../src/game/orig_input.cpp#L721) | `0x8dc980` | — | bridge 2, present 2 |
| [`orig_8dc980_radar_drag_frame`](../src/game/orig_input.cpp#L740) | `0x8dc980` | — | — |
| [`orig_8dc980_right_press`](../src/game/orig_input.cpp#L770) | `0x8dc980` | `0x8dc980` | orig 1 |
| [`orig_8dc980_left_press`](../src/game/orig_input.cpp#L842) | `0x8dc980` | — | — |
| [`release_sidebar`](../src/game/orig_input.cpp#L863) | — | — | bridge 1 |
| [`orig_8dc980_left_release`](../src/game/orig_input.cpp#L1054) | `0x8dc980` | `0x8dc980` | orig 1 |
| [`orig_8dc980_hotkey`](../src/game/orig_input.cpp#L1159) | `0x8dc980` | — | — |
| [`orig_8dc980_held_keys_frame`](../src/game/orig_input.cpp#L1215) | `0x8dc980` | `0x46cb00`, `0x46cb20` | orig 2 |

## orig_map

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_44c842_load_word`](../src/game/orig_map.cpp#L70) | `0x44c842` | — | — |
| [`orig_8d5fb0_pass1`](../src/game/orig_map.cpp#L76) | `0x8d5fb0` | — | — |
| [`orig_8d5fb0_pass2_special`](../src/game/orig_map.cpp#L88) | `0x8d5fb0` | — | — |
| [`orig_44dbd0_place_building`](../src/game/orig_map.cpp#L136) | `0x44dbd0` | — | — |
| [`orig_44df60_remove_building`](../src/game/orig_map.cpp#L176) | `0x44df60` | `0x44dfde`, `0x44e084` | orig 2 |
| [`orig_456210_concrete_tile`](../src/game/orig_map.cpp#L207) | `0x456210` | — | — |
| [`orig_8d5d80_crack_concrete`](../src/game/orig_map.cpp#L216) | `0x8d5d80` | — | — |
| [`orig_49886b_carryall_drop`](../src/game/orig_map.cpp#L243) | `0x49886b` | — | — |
| [`orig_497b90_harvest_spice`](../src/game/orig_map.cpp#L253) | `0x497b90` | — | — |
| [`orig_44e4d0_has_spice`](../src/game/orig_map.cpp#L271) | `0x44e4d0` | — | — |
| [`orig_49be60_spice_blob`](../src/game/orig_map.cpp#L276) | `0x49be60` | — | bridge 1 |
| [`orig_8eb700_change_tile`](../src/game/orig_map.cpp#L293) | `0x8eb700` | — | — |
| [`apply_unit`](../src/game/orig_map.cpp#L402) | — | — | bridge 8 |
| [`update_wall_frames_44e6d0`](../src/game/orig_map.cpp#L492) | — | `0x44e6d0` | orig 1 |
| [`orig_sync_objects`](../src/game/orig_map.cpp#L511) | — | `0x4563ef` | orig 1 |
| [`orig_air_moved`](../src/game/orig_map.cpp#L609) | — | — | bridge 2 |
| [`orig_494260_reserve_block_to`](../src/game/orig_map.cpp#L631) | `0x494260` | `0x493eb0` | bridge 1, orig 1 |
| [`orig_494260_release_block_from`](../src/game/orig_map.cpp#L666) | `0x494260` | — | — |
| [`orig_497b90_mcv_deploy`](../src/game/orig_map.cpp#L684) | `0x497b90` | — | — |
| [`orig_rebuild_from_state`](../src/game/orig_map.cpp#L694) | — | — | bridge 3 |

## orig_move

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_8d9e20_can_use`](../src/game/orig_move.cpp#L133) | `0x8d9e20` | — | — |
| [`orig_49f4a0_can_take_order`](../src/game/orig_move.cpp#L150) | `0x49f4a0` | — | — |
| [`orig_49e140_is_moving`](../src/game/orig_move.cpp#L160) | `0x49e140` | — | — |
| [`orig_49d280_on_building`](../src/game/orig_move.cpp#L167) | `0x49d280` | — | — |
| [`orig_45e020_dir`](../src/game/orig_move.cpp#L176) | `0x45e020` | — | — |
| [`orig_4a5270_unit_on_tile`](../src/game/orig_move.cpp#L183) | `0x4a5270` | — | — |
| [`orig_4a54a0_next_unit_on_tile`](../src/game/orig_move.cpp#L238) | `0x4a54a0` | — | — |
| [`orig_493eb0_turn_body`](../src/game/orig_move.cpp#L257) | `0x493eb0` | `0x493eb0` | orig 3 |
| [`orig_493f40_turn_turret`](../src/game/orig_move.cpp#L278) | `0x493f40` | `0x493f40` | orig 5 |
| [`orig_45dee0_free_adjacent`](../src/game/orig_move.cpp#L306) | `0x45dee0` | — | — |
| [`orig_497af0_move_aside`](../src/game/orig_move.cpp#L336) | `0x497af0` | — | — |
| [`orig_4936a0_get_next_square`](../src/game/orig_move.cpp#L357) | `0x4936a0` | `0x4936a0` | orig 53 |
| [`release_from_and_advance`](../src/game/orig_move.cpp#L575) | — | `0x494260`, `0x495560` | orig 4 |
| [`orig_494260_move_unit`](../src/game/orig_move.cpp#L589) | `0x494260` | `0x494260` | orig 30 |
| [`orig_495560_move_unit_simple`](../src/game/orig_move.cpp#L717) | `0x495560` | `0x495560` | orig 19 |
| [`orig_497b90_state7_move`](../src/game/orig_move.cpp#L799) | `0x497b90` | — | — |
| [`orig_497b90_state8_nudge`](../src/game/orig_move.cpp#L813) | `0x497b90` | — | — |
| [`orig_497b90_state9_move_aside`](../src/game/orig_move.cpp#L860) | `0x497b90` | `0x497e1a` | bridge 1, orig 5 |
| [`orig_497b90_stateA_clear_obstacle`](../src/game/orig_move.cpp#L912) | `0x497b90` | `0x497e1a` | orig 3 |
| [`orig_46bd40_alloc_index`](../src/game/orig_move.cpp#L933) | `0x46bd40` | — | bridge 1 |
| [`orig_46bdb0_free_index`](../src/game/orig_move.cpp#L945) | `0x46bdb0` | — | bridge 1 |
| [`orig_update_object_indices`](../src/game/orig_move.cpp#L950) | — | — | bridge 8 |
| [`orig_sync_legacy_fields`](../src/game/orig_move.cpp#L1026) | — | `0x4936a0` | bridge 5, orig 2, present 1 |
| [`bridge_after`](../src/game/orig_move.cpp#L1052) | — | `0x4936a0` | bridge 17, orig 1, present 1 |
| [`orig_reseat_at_rest`](../src/game/orig_move.cpp#L1102) | — | `0x45593e` | orig 6 |
| [`bridge_enter_order`](../src/game/orig_move.cpp#L1120) | — | `0x457810`, `0x49deb0` | bridge 4, orig 3 |
| [`bridge_goal`](../src/game/orig_move.cpp#L1156) | — | `0x457810`, `0x49deb0` | bridge 6, orig 8 |
| [`orig_bridge_drive`](../src/game/orig_move.cpp#L1203) | — | — | bridge 4 |

## orig_orders

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`reset_viewer_special_mirrors`](../src/game/orig_orders.cpp#L99) | — | — | bridge 3, present 3 |
| [`mirror_order_from_state`](../src/game/orig_orders.cpp#L125) | — | `0x457580`, `0x4576b0`, `0x457810` | bridge 19, orig 2 |
| [`orig_457580_scatter`](../src/game/orig_orders.cpp#L167) | `0x457580` | `0x457580` | orig 6 |
| [`orig_4576b0_stop`](../src/game/orig_orders.cpp#L206) | `0x4576b0` | `0x4576b0` | orig 3 |
| [`orig_49e120_bldg_set_state`](../src/game/orig_orders.cpp#L221) | `0x49e120` | `0x49e120` | orig 1 |
| [`orig_457710_building_stop`](../src/game/orig_orders.cpp#L228) | `0x457710` | — | — |
| [`orig_4553e0_can_ally`](../src/game/orig_orders.cpp#L236) | `0x4553e0` | — | — |
| [`orig_46eb00_drop_targets`](../src/game/orig_orders.cpp#L256) | `0x46eb00` | `0x46eb00` | bridge 3, orig 2 |
| [`orig_455fc0_bldg_pick`](../src/game/orig_orders.cpp#L286) | `0x455fc0` | `0x455fc0` | bridge 1, orig 5 |
| [`orig_4560f0_bldg_cancel`](../src/game/orig_orders.cpp#L315) | `0x4560f0` | `0x4560f0` | bridge 1, orig 4 |
| [`orig_457740_squares_free`](../src/game/orig_orders.cpp#L336) | `0x457740` | — | — |
| [`orig_455510_unit_pick`](../src/game/orig_orders.cpp#L352) | `0x455510` | `0x455510` | bridge 1, orig 3 |
| [`orig_455750_unit_cancel`](../src/game/orig_orders.cpp#L397) | `0x455750` | `0x455750` | orig 3 |
| [`orig_4572f0_starport_cancel`](../src/game/orig_orders.cpp#L420) | `0x4572f0` | `0x4572f0` | orig 3 |
| [`orig_457350_upgrade_pick`](../src/game/orig_orders.cpp#L430) | `0x457350` | `0x457350` | bridge 1, mirror 2, orig 6 |
| [`orig_457490_upgrade_cancel`](../src/game/orig_orders.cpp#L474) | `0x457490` | `0x457490` | bridge 1, mirror 2, orig 2 |
| [`orig_46e6b0_destroy_side`](../src/game/orig_orders.cpp#L501) | `0x46e6b0` | `0x46e6b0` | orig 1 |
| [`orig_46e9c0_ai_takeover`](../src/game/orig_orders.cpp#L526) | `0x46e9c0` | `0x46e9c0` | bridge 1, mirror 1, modern 1, orig 1 |
| [`orig_457810_process_order`](../src/game/orig_orders.cpp#L541) | `0x457810` | `0x456fb0`, `0x457810` | bridge 11, modern 4, orig 15, present 4 |
| [`pack_selected`](../src/game/orig_orders.cpp#L973) | — | — | modern 4 |
| [`append_selected_bldgs`](../src/game/orig_orders.cpp#L988) | — | — | modern 1 |
| [`pack_459450_move`](../src/game/orig_orders.cpp#L1005) | — | — | modern 2 |
| [`pack_459540_harvester_return`](../src/game/orig_orders.cpp#L1013) | — | — | modern 2 |
| [`pack_4595e0_repair_selected`](../src/game/orig_orders.cpp#L1020) | — | — | modern 2 |
| [`pack_459690_repair_one`](../src/game/orig_orders.cpp#L1029) | — | — | modern 5 |
| [`pack_4596f0_attack_unit`](../src/game/orig_orders.cpp#L1039) | — | — | modern 2 |
| [`pack_459800_attack_building`](../src/game/orig_orders.cpp#L1048) | — | — | modern 2 |
| [`pack_4598d0_attack_tile`](../src/game/orig_orders.cpp#L1062) | — | — | modern 2 |
| [`pack_459ab0_retreat`](../src/game/orig_orders.cpp#L1081) | — | — | modern 2 |
| [`pack_459b50_ally`](../src/game/orig_orders.cpp#L1088) | — | — | modern 5 |
| [`orig_459b50_ally_selected`](../src/game/orig_orders.cpp#L1102) | `0x459b50` | — | — |
| [`pack_459c40_stop`](../src/game/orig_orders.cpp#L1120) | — | — | modern 1 |
| [`pack_459d20_bldg_attack_unit`](../src/game/orig_orders.cpp#L1128) | — | — | modern 4 |
| [`pack_459de0_bldg_attack_bldg`](../src/game/orig_orders.cpp#L1140) | — | — | modern 1 |
| [`pack_459ea0_set_primary`](../src/game/orig_orders.cpp#L1146) | — | — | modern 3 |
| [`pack_param`](../src/game/orig_orders.cpp#L1157) | — | — | modern 4 |
| [`pack_459fd0_place`](../src/game/orig_orders.cpp#L1166) | — | — | modern 2 |
| [`pack_45a440_special`](../src/game/orig_orders.cpp#L1173) | — | — | modern 2 |
| [`pack_none`](../src/game/orig_orders.cpp#L1180) | — | — | modern 3 |

## orig_path

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_42b590_log`](../src/game/orig_path.cpp#L17) | `0x42b590` | — | — |
| [`orig_44da90_free_infantry_slot`](../src/game/orig_path.cpp#L45) | `0x44da90` | — | — |
| [`orig_8d9e20_can_unit_use_square`](../src/game/orig_path.cpp#L65) | `0x8d9e20` | — | — |
| [`orig_8da5b0_cursor_square_usable`](../src/game/orig_path.cpp#L230) | `0x8da5b0` | — | — |
| [`orig_45de30_next_square`](../src/game/orig_path.cpp#L242) | `0x45de30` | — | — |
| [`orig_45deb0_turn`](../src/game/orig_path.cpp#L256) | `0x45deb0` | — | — |
| [`orig_45e0e0_best_angle`](../src/game/orig_path.cpp#L265) | `0x45e0e0` | — | — |
| [`orig_45fd40_line_setup`](../src/game/orig_path.cpp#L292) | `0x45fd40` | — | — |
| [`orig_45fe20_line_step`](../src/game/orig_path.cpp#L320) | `0x45fe20` | — | — |
| [`orig_45e960_scan_line`](../src/game/orig_path.cpp#L336) | `0x45e960` | — | — |
| [`orig_45e890_closest`](../src/game/orig_path.cpp#L376) | `0x45e890` | — | — |
| [`orig_45e1a0_follow_wall`](../src/game/orig_path.cpp#L405) | `0x45e1a0` | — | — |
| [`orig_45e3b0_follow_both`](../src/game/orig_path.cpp#L454) | `0x45e3b0` | — | — |
| [`orig_45eaf0_find_route`](../src/game/orig_path.cpp#L550) | `0x45eaf0` | — | — |
| [`orig_45f970_remove_loops`](../src/game/orig_path.cpp#L833) | `0x45f970` | — | — |
| [`orig_45fa10_drop_corners`](../src/game/orig_path.cpp#L856) | `0x45fa10` | — | — |
| [`orig_45fb00_straighten`](../src/game/orig_path.cpp#L887) | `0x45fb00` | — | local 4 |
| [`orig_45fcc0_smooth_route`](../src/game/orig_path.cpp#L937) | `0x45fcc0` | — | — |
| [`orig_4936a0_fresh_route`](../src/game/orig_path.cpp#L957) | `0x4936a0` | `0x4936a0` | bridge 2, orig 6 |
| [`orig_4936a0_detour_route`](../src/game/orig_path.cpp#L1027) | `0x4936a0` | `0x4936a0` | orig 2 |

## orig_production

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_8d76d0_speed_pct`](../src/game/orig_production.cpp#L60) | `0x8d76d0` | — | — |
| [`orig_442b10_bldg_speed`](../src/game/orig_production.cpp#L74) | `0x442b10` | — | — |
| [`orig_442a00_unit_speed`](../src/game/orig_production.cpp#L85) | `0x442a00` | — | — |
| [`orig_8dc460_bldg_speed`](../src/game/orig_production.cpp#L110) | `0x8dc460` | — | — |
| [`orig_8dc400_unit_speed`](../src/game/orig_production.cpp#L115) | `0x8dc400` | — | — |
| [`orig_8dc4b0_unit_cost`](../src/game/orig_production.cpp#L120) | `0x8dc4b0` | — | — |
| [`orig_8dc520_bldg_cost`](../src/game/orig_production.cpp#L127) | `0x8dc520` | — | — |
| [`orig_46c720_spend`](../src/game/orig_production.cpp#L134) | `0x46c720` | `0x46c720` | orig 3 |
| [`orig_46c450_my_building`](../src/game/orig_production.cpp#L146) | `0x46c450` | — | — |
| [`orig_4431d0_can_upgrade`](../src/game/orig_production.cpp#L160) | `0x4431d0` | — | — |
| [`orig_442c20_build_pos`](../src/game/orig_production.cpp#L196) | `0x442c20` | — | — |
| [`orig_4466e0_special_picks`](../src/game/orig_production.cpp#L251) | `0x4466e0` | — | — |
| [`refresh_special_mirrors`](../src/game/orig_production.cpp#L271) | — | — | bridge 3, present 3 |
| [`orig_4467e0_do_icon_build`](../src/game/orig_production.cpp#L296) | `0x4467e0` | `0x4467e0`, `0x446b6c` | bridge 5, mirror 2, orig 28 |
| [`orig_8e8200_cond27`](../src/game/orig_production.cpp#L492) | `0x8e8200` | — | — |
| [`orig_8e8280_cond28`](../src/game/orig_production.cpp#L505) | `0x8e8280` | — | — |

## orig_render

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_427d50_foundations`](../src/game/orig_render.cpp#L250) | `0x427d50` | — | — |
| [`orig_42af00_ground_infantry`](../src/game/orig_render.cpp#L287) | `0x42af00` | — | — |
| [`orig_45d550_particles`](../src/game/orig_render.cpp#L312) | `0x45d550` | — | — |
| [`orig_4282f0_explosions`](../src/game/orig_render.cpp#L331) | `0x4282f0` | — | — |
| [`orig_42a5d0_air`](../src/game/orig_render.cpp#L373) | `0x42a5d0` | — | — |
| [`orig_428e30_objects`](../src/game/orig_render.cpp#L439) | `0x428e30` | — | — |
| [`orig_428070_bullets`](../src/game/orig_render.cpp#L632) | `0x428070` | — | — |
| [`orig_428220_puffs`](../src/game/orig_render.cpp#L675) | `0x428220` | — | — |
| [`orig_423fb0_shroud`](../src/game/orig_render.cpp#L691) | `0x423fb0` | — | — |
| [`orig_44e580_frame_of_mask`](../src/game/orig_render.cpp#L716) | `0x44e580` | — | — |
| [`orig_44e580_wall_frame`](../src/game/orig_render.cpp#L721) | `0x44e580` | — | — |
| [`orig_8e1ad0_radar_terrain`](../src/game/orig_render.cpp#L764) | `0x8e1ad0` | — | — |
| [`orig_423d20_terrain`](../src/game/orig_render.cpp#L799) | `0x423d20` | — | — |
| [`orig_428ca0_battlefield`](../src/game/orig_render.cpp#L826) | `0x428ca0` | — | — |
| [`orig_423c50_drag_box`](../src/game/orig_render.cpp#L836) | `0x423c50` | — | — |
| [`orig_426000_radar`](../src/game/orig_render.cpp#L842) | `0x426000` | — | — |

## orig_states

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`mirror_refinery`](../src/game/orig_states.cpp#L67) | — | — | bridge 1 |
| [`orig_4a4740_building`](../src/game/orig_states.cpp#L93) | `0x4a4740` | — | — |
| [`orig_4a5f80_nearest_building`](../src/game/orig_states.cpp#L114) | `0x4a5f80` | — | — |
| [`orig_4a47f0_adjacent_square`](../src/game/orig_states.cpp#L143) | `0x4a47f0` | — | — |
| [`orig_44d970_thick_neighbour`](../src/game/orig_states.cpp#L167) | `0x44d970` | — | — |
| [`orig_44d760_find_spice`](../src/game/orig_states.cpp#L189) | `0x44d760` | — | — |
| [`orig_49e290_free_square_near`](../src/game/orig_states.cpp#L229) | `0x49e290` | — | — |
| [`orig_494050_set_action`](../src/game/orig_states.cpp#L267) | `0x494050` | `0x494050` | orig 3 |
| [`orig_4940d0_infantry_anim`](../src/game/orig_states.cpp#L278) | `0x4940d0` | `0x4940d0` | orig 15 |
| [`orig_46d2e0_change_owner`](../src/game/orig_states.cpp#L354) | `0x46d2e0` | `0x45593e`, `0x46d2e0`, `0x49deb0` | bridge 30, orig 18 |
| [`orig_46d6d0_capture`](../src/game/orig_states.cpp#L431) | `0x46d6d0` | — | — |
| [`state_b`](../src/game/orig_states.cpp#L443) | `0x497b90` | — | — |
| [`state_c`](../src/game/orig_states.cpp#L452) | `0x497b90` | `0x497b90`, `0x497e1a`, `0x8d4a60` | mirror 1, orig 16 |
| [`state_d`](../src/game/orig_states.cpp#L518) | `0x497b90` | `0x497e1a` | orig 7 |
| [`state_e`](../src/game/orig_states.cpp#L570) | `0x497b90` | `0x497e1a` | orig 4 |
| [`state_f`](../src/game/orig_states.cpp#L606) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 3 |
| [`state_10`](../src/game/orig_states.cpp#L637) | `0x497b90` | `0x497e1a` | orig 5 |
| [`state_12`](../src/game/orig_states.cpp#L660) | `0x497b90` | `0x497e1a` | orig 1 |
| [`state_17`](../src/game/orig_states.cpp#L672) | `0x497b90` | `0x497b90`, `0x497e1a` | bridge 1, orig 3 |
| [`state_18`](../src/game/orig_states.cpp#L732) | `0x497b90` | `0x497e1a` | orig 5 |
| [`state_19`](../src/game/orig_states.cpp#L769) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 4 |
| [`state_1a`](../src/game/orig_states.cpp#L821) | `0x497b90` | `0x497e1a` | orig 6 |
| [`state_1e`](../src/game/orig_states.cpp#L848) | `0x497b90` | `0x497b90`, `0x497e1a` | bridge 3, orig 5 |
| [`state_1f`](../src/game/orig_states.cpp#L878) | `0x497b90` | `0x497b90`, `0x497e1a`, `0x49b3f1` | bridge 4, orig 7 |
| [`state_20`](../src/game/orig_states.cpp#L913) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 6 |
| [`state_21`](../src/game/orig_states.cpp#L950) | `0x497b90` | `0x497b90`, `0x497e1a` | orig 1 |
| [`take_over_inputs`](../src/game/orig_states.cpp#L965) | — | `0x457810` | orig 2 |
| [`orig_dispatch_state`](../src/game/orig_states.cpp#L979) | — | `0x45593e` | orig 2 |
| [`sync_order`](../src/game/orig_states.cpp#L1038) | — | `0x457810` | bridge 11, orig 1, present 3 |
| [`on_order_entered`](../src/game/orig_states.cpp#L1065) | — | `0x457810` | orig 7 |
| [`orig_457810_deploy`](../src/game/orig_states.cpp#L1094) | `0x457810` | `0x457810` | orig 2 |

## ui_screens

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`orig_43dcb0_mp_scores`](../src/game/ui_screens.cpp#L2392) | `0x43dcb0` | — | — |

## world

| C++ definition | Direct | Site | Audit records by role |
| --- | --- | --- | --- |
| [`draw_map_concrete`](../src/game/world.cpp#L32) | — | `0x8d5fb0` | orig 2 |
| [`map_bloom_timer`](../src/game/world.cpp#L42) | — | `0x8d5fb0` | orig 1 |
| [`GameWorld::lay_concrete_456210`](../src/game/world.cpp#L54) | — | `0x456210` | mirror 3, orig 3, present 1 |
| [`GameWorld::clear_damage_44dac0`](../src/game/world.cpp#L82) | — | `0x44dac0` | orig 1 |
| [`GameWorld::create_building_4563b0`](../src/game/world.cpp#L90) | — | `0x4563ef`, `0x46bd40` | bridge 10, orig 8 |
| [`GameWorld::create_map_objects`](../src/game/world.cpp#L163) | — | `0x8d5fb0` | bridge 5, mirror 2, orig 7 |
| [`GameWorld::orig_8d5fb0_map_worms`](../src/game/world.cpp#L236) | `0x8d5fb0` | — | — |
| [`sync_order_from_combat_state`](../src/game/world.cpp#L271) | — | — | bridge 14 |
| [`GameWorld::load_mission`](../src/game/world.cpp#L330) | `0x46e7a0`, `0x4a45d0` | `0x44dac0`, `0x45593e`, `0x456210`, `0x4563ef` | bridge 61, mirror 1, modern 7, orig 5, present 16 |
| [`GameWorld::load_skirmish`](../src/game/world.cpp#L494) | — | `0x44dac0`, `0x45593e`, `0x456210`, `0x4563ef`, `0x8d5fb0` | bridge 70, mirror 1, modern 8, orig 7, present 17 |
| [`GameWorld::load_multiplayer`](../src/game/world.cpp#L781) | — | `0x44dac0`, `0x456210`, `0x4563ef`, `0x8d5fb0` | bridge 70, mirror 1, modern 11, orig 4, present 17 |
| [`GameWorld::add_hud_message`](../src/game/world.cpp#L1032) | — | — | present 2 |
| [`GameWorld::reveal_shroud_circle_for`](../src/game/world.cpp#L1049) | — | — | bridge 2, present 1 |
| [`GameWorld::orig_44cff0_reveal_units`](../src/game/world.cpp#L1126) | `0x44cff0` | — | orig 1 |
| [`GameWorld::rebuild_viewer_shroud`](../src/game/world.cpp#L1142) | — | — | present 2 |
| [`GameWorld::update_shroud_tiles`](../src/game/world.cpp#L1155) | — | — | bridge 1, present 2 |
| [`GameWorld::rebuild_occupancy`](../src/game/world.cpp#L1249) | — | — | mirror 13 |
| [`GameWorld::orig_move_to`](../src/game/world.cpp#L1314) | — | `0x4936a0` | bridge 4, orig 2 |
| [`GameWorld::select_in_box`](../src/game/world.cpp#L1517) | — | `0x46cb00`, `0x46cb20`, `0x46cb40`, `0x46d6d0`, `0x4a5a50` | orig 7 |
| [`GameWorld::spawn_move_puff`](../src/game/world.cpp#L1589) | — | — | present 5 |
| [`GameWorld::command_move`](../src/game/world.cpp#L1624) | — | — | modern 1 |
| [`GameWorld::start_building_production`](../src/game/world.cpp#L1741) | — | — | bridge 2, present 1 |
| [`GameWorld::start_unit_production`](../src/game/world.cpp#L1765) | — | — | bridge 4, present 2 |
| [`GameWorld::starport_purchase_basket`](../src/game/world.cpp#L1883) | — | `0x45a2b0` | orig 1 |
| [`GameWorld::fire_airstrike_at`](../src/game/world.cpp#L1897) | — | — | bridge 1 |
| [`GameWorld::fire_superweapon_unit`](../src/game/world.cpp#L1905) | — | — | present 1 |
| [`GameWorld::set_unit_state`](../src/game/world.cpp#L1936) | `0x49deb0` | `0x49deb0` | orig 12 |
| [`GameWorld::deselect_all`](../src/game/world.cpp#L2015) | — | — | present 2 |
| [`GameWorld::spend_money`](../src/game/world.cpp#L2057) | — | `0x46c720` | orig 3 |
| [`GameWorld::refund_money`](../src/game/world.cpp#L2071) | — | `0x8d5e10` | orig 4 |
| [`GameWorld::add_spice`](../src/game/world.cpp#L2088) | — | `0x46c790`, `0x497e1a` | orig 2 |
| [`GameWorld::update_spice_storage`](../src/game/world.cpp#L2101) | `0x44abe0` | `0x44abe0`, `0x46c7d0` | orig 4 |
| [`GameWorld::can_deploy_mcv`](../src/game/world.cpp#L2249) | `0x443250`, `0x8fcb60` | — | — |
| [`GameWorld::place_mcv_conyard`](../src/game/world.cpp#L2276) | — | `0x497e1a` | orig 1 |
| [`GameWorld::assign_control_group`](../src/game/world.cpp#L2318) | — | — | bridge 2 |
| [`GameWorld::recall_control_group`](../src/game/world.cpp#L2333) | — | — | test 3 |
| [`GameWorld::select_next_unit`](../src/game/world.cpp#L2358) | — | — | test 3 |
| [`GameWorld::recalc_power`](../src/game/world.cpp#L2423) | — | `0x46ca00` | orig 2 |
| [`GameWorld::validate_side_queues_and_prereqs`](../src/game/world.cpp#L2476) | — | `0x46bff0`, `0x46c640`, `0x46c680`, `0x46c6d0` | bridge 3, mirror 1, orig 10, present 1 |
| [`GameWorld::refresh_viewer_sidebar_lists`](../src/game/world.cpp#L2591) | — | — | bridge 5, present 13 |
| [`GameWorld::place_building`](../src/game/world.cpp#L2771) | — | `0x457810` | orig 1 |
| [`GameWorld::sell_building_by_id`](../src/game/world.cpp#L2804) | — | — | present 1 |
| [`GameWorld::orig_8d5fb0_place_player`](../src/game/world.cpp#L2903) | `0x8d5fb0` | — | — |
| [`GameWorld::step`](../src/game/world.cpp#L2975) | `0x44aca0` | `0x446690`, `0x44a9f0`, `0x44c4f0`, `0x458e90` | bridge 1, modern 1, orig 9, present 12 |
| [`GameWorld::compact_dead_entities`](../src/game/world.cpp#L3150) | — | — | bridge 4, present 1 |
| [`GameWorld::step_starport_for_side`](../src/game/world.cpp#L3176) | `0x46ddc0` | `0x46ddc0` | orig 7 |
| [`GameWorld::step_economy_and_production`](../src/game/world.cpp#L3215) | `0x46c7d0` | `0x46c7d0` | orig 20 |
| [`GameWorld::note_hostile_attack`](../src/game/world.cpp#L3297) | — | — | bridge 2 |
| [`GameWorld::release_unit_tile_claims`](../src/game/world.cpp#L3360) | — | `0x49cde0` | bridge 10, orig 1 |
| [`GameWorld::kill_unit`](../src/game/world.cpp#L3378) | `0x49cde0` | `0x46d2e0`, `0x49ca10`, `0x49cde0`, `0x49d170`, `0x49d2e0`, `0x49deb0`, `0x49f8f0` | bridge 14, orig 13, present 6 |
| [`GameWorld::count_building_kill`](../src/game/world.cpp#L3506) | — | `0x49d2e0` | bridge 1, orig 3 |
| [`GameWorld::step_units`](../src/game/world.cpp#L3518) | — | `0x494cd0`, `0x494fd0`, `0x497b90`, `0x499e29`, `0x49d2e0` | bridge 9, orig 15, present 3 |
| [`GameWorld::step_buildings`](../src/game/world.cpp#L3763) | — | — | present 1 |
| [`GameWorld::spawn_bullet`](../src/game/world.cpp#L3797) | `0x456a30` | `0x456a30` | bridge 7, local 1, orig 16 |
| [`GameWorld::shot_scatter`](../src/game/world.cpp#L3868) | — | `0x495b90` | orig 2 |
| [`GameWorld::fire_weapon`](../src/game/world.cpp#L3879) | `0x495b90`, `0x496030` | — | — |
| [`GameWorld::step_projectiles`](../src/game/world.cpp#L3915) | — | — | bridge 1 |
| [`GameWorld::step_projectile_one`](../src/game/world.cpp#L3934) | `0x49be60` | `0x49be60` | bridge 1, mirror 1, orig 24, present 1 |
| [`GameWorld::damage_tiles_49d2e0`](../src/game/world.cpp#L4158) | — | `0x49d2e0`, `0x49d82b`, `0x49dd42` | bridge 1, mirror 1, orig 6, present 1 |
| [`GameWorld::spawn_explosion`](../src/game/world.cpp#L4247) | — | `0x456a30`, `0x495b90`, `0x49be60`, `0x49ca10`, `0x49cde0`, `0x49d2e0`, `0x8d4ce0` | bridge 4, orig 8 |
| [`GameWorld::step_explosion_one`](../src/game/world.cpp#L4279) | — | `0x458e90`, `0x46bdb0` | bridge 10, orig 4 |
| [`GameWorld::step_explosions`](../src/game/world.cpp#L4318) | — | — | bridge 4, present 2 |
| [`GameWorld::starport_cancel_all_orders`](../src/game/world.cpp#L4384) | — | — | orig 1, present 1 |
| [`GameWorld::starport_add_to_basket_for`](../src/game/world.cpp#L4399) | — | `0x456fd0` | orig 3 |
| [`GameWorld::starport_remove_from_basket_for`](../src/game/world.cpp#L4423) | — | `0x4570d0` | orig 3 |
| [`GameWorld::push_worm_particle`](../src/game/world.cpp#L4449) | — | — | present 1 |
| [`GameWorld::bloom_respawn`](../src/game/world.cpp#L4496) | — | `0x44f110` | bridge 5, mirror 1, orig 1 |
| [`GameWorld::step_crates_and_blooms`](../src/game/world.cpp#L4513) | — | `0x44e800` | bridge 13, mirror 2, orig 3 |
| [`GameWorld::pickup_crate`](../src/game/world.cpp#L4662) | — | `0x46c7b0`, `0x8d4ce0` | bridge 4, mirror 1, orig 11, present 1 |
| [`GameWorld::enqueue_order`](../src/game/world.cpp#L4893) | — | — | modern 1 |
| [`GameWorld::submit_order`](../src/game/world.cpp#L4936) | — | — | modern 4 |
| [`GameWorld::submit_ai_order`](../src/game/world.cpp#L4949) | — | `0x45bf00` | modern 3, orig 1 |
