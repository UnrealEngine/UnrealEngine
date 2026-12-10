# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Python binding and system-instance lifetime coverage for versioned emitter settings.

Run with UnrealEditor-Cmd -run=pythonscript -script=<this file>.
"""

import sys
import unittest
import uuid

import unreal


class EmitterVersionSettingsTest(unittest.TestCase):
    def setUp(self):
        self.api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem)
        self.assets = unreal.AssetToolsHelpers.get_asset_tools()
        self.path = "/Game/Automation/NiagaraEditApiEmitters_" + uuid.uuid4().hex
        self.system = self.assets.create_asset("NS_Settings", self.path, unreal.NiagaraSystem, unreal.NiagaraSystemFactoryNew())
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, self.system)
        self.handle = self.api.systems.add_empty_emitter(self.system)
        self.settings = self.api.emitters.get_version_settings(self.system, self.handle)

    def test_sets_reach_other_settings_with_property_enforcement_on_and_off(self):
        cvar = "Editor.Scripting.EnforceEditorPropertyAccess"
        console = unreal.SystemLibrary
        previous = console.get_console_variable_string_value(cvar)
        self.addCleanup(console.execute_console_command, None, cvar + " " + previous)
        same_version = self.api.emitters.get_version_settings(self.system, self.handle)
        sibling = self.api.emitters.get_version_settings(self.system, self.api.systems.add_empty_emitter(self.system))
        for mode in (0, 1):
            with self.subTest(enforce=mode):
                console.execute_console_command(None, f"{cvar} {mode}")
                self.assertEqual(console.get_console_variable_bool_value(cvar), bool(mode))
                self.settings.set_determinism_mode(unreal.NiagaraDeterminismMode.FIXED if mode else unreal.NiagaraDeterminismMode.UNIQUE)
                self.settings.set_random_seed(937 + mode)
                self.assertEqual(same_version.get_random_seed(), 937 + mode)
                self.assertNotEqual(sibling.get_random_seed(), 937 + mode)
                self.settings.set_allocation_mode(unreal.ParticleAllocationMode.MANUAL_ESTIMATE)
                self.settings.set_pre_allocation_count(75 + mode)
                with self.assertRaisesRegex(Exception, "non-negative"):
                    self.settings.set_pre_allocation_count(-1)
                self.assertEqual(same_version.get_pre_allocation_count(), 75 + mode)
                self.assertEqual(self.settings.version_id, same_version.get_editor_property("version_id"))
                with self.assertRaises(Exception):
                    self.settings.version_id = unreal.NiagaraEmitterVersionId()

    def test_settings_are_functions_not_properties(self):
        for name in ("local_space", "random_seed", "sim_target", "fixed_bounds"):
            self.assertFalse(hasattr(self.settings, name), name)
            with self.assertRaises(Exception):
                self.settings.set_editor_property(name, None)
        self.assertTrue(callable(self.settings.get_requires_persistent_ids))
        self.assertTrue(callable(self.settings.set_max_gpu_particles_spawn_per_frame))
        self.assertIn("determinism", self.settings.set_random_seed.__doc__)

    def test_refused_values_raise_and_change_nothing(self):
        self.settings.set_determinism_mode(unreal.NiagaraDeterminismMode.DISABLED)
        seed = self.settings.get_random_seed()
        with self.assertRaisesRegex(Exception, "(?i)determinism"):
            self.settings.set_random_seed(seed + 1)
        self.assertEqual(self.settings.get_random_seed(), seed)
        self.settings.set_sim_target(unreal.NiagaraSimTarget.CPU_SIM)
        with self.assertRaisesRegex(Exception, "GPU"):
            self.settings.set_max_gpu_particles_spawn_per_frame(135)
        self.settings.set_sim_target(unreal.NiagaraSimTarget.GPU_COMPUTE_SIM)
        self.settings.set_max_gpu_particles_spawn_per_frame(135)
        self.assertEqual(self.settings.get_max_gpu_particles_spawn_per_frame(), 135)
        with self.assertRaises(TypeError):
            self.settings.set_sim_target("unknown simulation target")
        dependency = unreal.NiagaraDataInterfaceEmitterBinding()
        dependency.set_editor_property("emitter_name", "NoSuchEmitter")
        with self.assertRaisesRegex(Exception, "NoSuchEmitter"):
            self.settings.set_emitter_dependencies([dependency])
        self.assertEqual(len(self.settings.get_emitter_dependencies()), 0)

    def test_structs_and_arrays_are_detached_values(self):
        self.settings.set_attributes_to_preserve(["Particle.Age"])
        values = self.settings.get_attributes_to_preserve()
        values.append("Particle.Position")
        self.assertEqual(list(self.settings.get_attributes_to_preserve()), ["Particle.Age"])
        self.settings.set_attributes_to_preserve(values)
        self.assertEqual(list(self.settings.get_attributes_to_preserve()), list(values))
        self.settings.set_calculate_bounds_mode(unreal.NiagaraEmitterCalculateBoundMode.FIXED)
        box = self.settings.get_fixed_bounds()
        minimum = box.min
        minimum.x -= 10
        box.min = minimum
        self.assertNotEqual(self.settings.get_fixed_bounds().min.x, minimum.x)
        self.settings.set_fixed_bounds(box)
        self.assertEqual(self.settings.get_fixed_bounds().min.x, minimum.x)

    def test_several_sets_share_a_scoped_transaction(self):
        self.settings.set_determinism_mode(unreal.NiagaraDeterminismMode.DISABLED)
        with unreal.ScopedEditorTransaction("Edit several emitter settings"):
            self.settings.set_determinism_mode(unreal.NiagaraDeterminismMode.UNIQUE)
            self.settings.set_random_seed(741)
            self.settings.set_local_space(True)
        self.assertEqual(self.settings.get_random_seed(), 741)
        self.assertTrue(self.settings.get_local_space())

    def test_stale_and_foreign_targets(self):
        system_ops = self.api.systems
        emitter_id = self.handle.get_editor_property("id")
        system_ops.rename_emitter(self.system, self.handle, "Sparks")
        self.settings.set_local_space(True)
        duplicate = self.assets.duplicate_asset("NS_Copy", self.path, self.system)
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, duplicate)
        with self.assertRaises(Exception):
            self.api.emitters.get_version_settings(duplicate, self.handle)
        with self.assertRaises(Exception):
            self.api.emitters.get_version_settings(self.system, unreal.NiagaraEmitterHandle())
        lightweight = self.api.lightweight.add_lightweight_emitter(self.system)
        with self.assertRaisesRegex(Exception, "lightweight"):
            self.api.emitters.get_version_settings(self.system, lightweight)
        system_ops.remove_emitter(self.system, self.handle)
        with self.assertRaisesRegex(Exception, "stale"):
            self.settings.get_local_space()
        with self.assertRaisesRegex(Exception, "stale"):
            self.settings.set_local_space(False)
        other = self.api.emitters.get_version_settings(duplicate, system_ops.get_emitter_handle(duplicate, emitter_id))
        self.assertTrue(other.get_local_space())

    def test_standalone_and_instance_edit_independently(self):
        source = self.assets.create_asset("NE_Settings", self.path, unreal.NiagaraEmitter, unreal.NiagaraEmitterFactoryNew())
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, source)
        version, = self.api.emitters.get_versions(source)
        self.assertEqual((version.major_version, version.minor_version, version.exposed), (1, 0, True))
        standalone = self.api.emitters.get_asset_version_settings(source, version.id)
        self.assertEqual(standalone.version_id, version.id)
        with self.assertRaises(TypeError):
            self.api.emitters.get_asset_version_settings(source, unreal.NiagaraScriptVersionId())
        with self.assertRaises(Exception):
            self.api.emitters.get_asset_version_settings(source, unreal.NiagaraEmitterVersionId())
        standalone.set_local_space(True)
        handle = self.api.systems.add_emitter(self.system, source)
        instance = self.api.emitters.get_version_settings(self.system, handle)
        self.assertTrue(instance.get_local_space())
        instance.set_local_space(False)
        self.assertTrue(standalone.get_local_space())


result = unittest.TextTestRunner(stream=sys.stdout, verbosity=2).run(
    unittest.defaultTestLoader.loadTestsFromTestCase(EmitterVersionSettingsTest))
if not result.wasSuccessful():
    raise RuntimeError("Niagara edit API emitter tests failed")
unreal.log("NIAGARA_EDIT_API_EMITTERS_PASSED")
