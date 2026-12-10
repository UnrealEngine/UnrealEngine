# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Run with UnrealEditor-Cmd -run=pythonscript -script=<this file>."""

import sys
import unittest
import uuid

import unreal


class SystemInspectionApiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem)
        cls.asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
        cls.system = cls.asset_tools.create_asset(
            "NS_Inspection", "/Game/Automation/NiagaraInspection_" + uuid.uuid4().hex,
            unreal.NiagaraSystem, unreal.NiagaraSystemFactoryNew())

    @classmethod
    def tearDownClass(cls):
        if not unreal.EditorAssetLibrary.delete_loaded_asset(cls.system):
            raise AssertionError("Could not remove the unsaved inspection fixture")

    def test_handles_are_value_results(self):
        handles = self.api.systems.get_emitter_handles(self.system)
        self.assertEqual(len(handles), 0)
        self.assertEqual(list(handles), list(self.system.get_editor_property("emitter_handles")))
        handles.append(unreal.NiagaraEmitterHandle())
        self.assertEqual(len(handles), 1)
        self.assertEqual(len(self.api.systems.get_emitter_handles(self.system)), 0)
        self.assertEqual(len(self.system.get_editor_property("emitter_handles")), 0)

    def test_scripts_are_existing_system_objects(self):
        spawn = self.api.systems.get_system_spawn_script(self.system)
        update = self.api.systems.get_system_update_script(self.system)
        self.assertIsInstance(spawn, unreal.NiagaraScript)
        self.assertIsInstance(update, unreal.NiagaraScript)
        self.assertNotEqual(spawn, update)
        self.assertEqual(spawn.get_outer(), self.system)
        self.assertEqual(update.get_outer(), self.system)
        self.assertEqual(self.api.systems.get_system_spawn_script(self.system), spawn)
        self.assertEqual(self.api.systems.get_system_update_script(self.system), update)


    def test_composition_uses_system_local_ids(self):
        systems = self.api.systems
        path = "/Game/Automation/NiagaraComposition_" + uuid.uuid4().hex
        system = self.asset_tools.create_asset("NS_Composition", path, unreal.NiagaraSystem, unreal.NiagaraSystemFactoryNew())
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, system)
        source = self.asset_tools.create_asset("NE_Source", path, unreal.NiagaraEmitter, unreal.NiagaraEmitterFactoryNew())
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, source)
        with self.assertRaisesRegex(Exception, "version"):
            systems.add_emitter(system, source, unreal.GuidLibrary.new_guid())
        self.assertEqual(len(systems.get_emitter_handles(system)), 0)

        compilation = self.api.compilation
        status = unreal.NiagaraEditApiCompileStatus
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        handle = systems.add_emitter(system, source)
        emitter_id = handle.get_editor_property("id")
        self.assertIn(compilation.get_compile_state(system).status, (status.COMPILING, status.UP_TO_DATE))
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        sibling = systems.add_empty_emitter(system)
        self.assertIn(compilation.get_compile_state(system).status, (status.COMPILING, status.UP_TO_DATE))
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        systems.rename_emitter(system, handle, "Sparks")
        self.assertIn(compilation.get_compile_state(system).status, (status.COMPILING, status.UP_TO_DATE))
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        with self.assertRaisesRegex(Exception, "numeric"):
            systems.rename_emitter(system, handle, "Sparks_1")
        current = systems.get_emitter_handle(system, emitter_id)
        self.assertEqual(str(current.get_editor_property("name")), "Sparks")
        self.assertEqual(current.get_editor_property("id"), emitter_id)
        self.assertNotEqual(handle.get_editor_property("name"), current.get_editor_property("name"))
        with self.assertRaisesRegex(Exception, "already in use"):
            systems.rename_emitter(system, sibling, "Sparks")
        with self.assertRaises(Exception):
            systems.rename_emitter(system, handle, "System")
        systems.set_emitter_enabled(system, handle, False)
        self.assertIn(compilation.get_compile_state(system).status, (status.COMPILING, status.UP_TO_DATE))
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        self.assertFalse(systems.get_emitter_handle(system, emitter_id).get_editor_property("is_enabled"))
        self.assertTrue(systems.get_emitter_handle(system, sibling.get_editor_property("id")).get_editor_property("is_enabled"))

        duplicate = self.asset_tools.duplicate_asset("NS_Duplicate", path, system)
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, duplicate)
        self.assertIsInstance(emitter_id, unreal.Guid)
        systems.rename_emitter(duplicate, handle, "CopyOnly")
        self.assertEqual(str(systems.get_emitter_handle(duplicate, emitter_id).name), "CopyOnly")
        self.assertEqual(str(systems.get_emitter_handle(system, emitter_id).name), "Sparks")
        with self.assertRaisesRegex(Exception, "has no emitter"):
            systems.set_emitter_enabled(system, unreal.NiagaraEmitterHandle(), True)
        with self.assertRaisesRegex(Exception, "has no emitter"):
            systems.get_emitter_handle(system, unreal.GuidLibrary.new_guid())
        systems.remove_emitter(system, handle)
        self.assertIn(compilation.get_compile_state(system).status, (status.COMPILING, status.UP_TO_DATE))
        self.assertEqual(compilation.compile(system).status, status.UP_TO_DATE)
        with self.assertRaises(Exception):
            systems.rename_emitter(system, handle, "Stale")
        self.assertEqual(len(systems.get_emitter_handles(system)), 1)
        self.assertEqual(unreal.load_asset(path + "/NE_Source"), source)

    def test_common_edits_on_a_lightweight_handle(self):
        system = self.asset_tools.create_asset(
            "NS_Lightweight", "/Game/Automation/NiagaraComposition_" + uuid.uuid4().hex,
            unreal.NiagaraSystem, unreal.NiagaraSystemFactoryNew())
        self.addCleanup(unreal.EditorAssetLibrary.delete_loaded_asset, system)
        systems = self.api.systems
        handle = self.api.lightweight.add_lightweight_emitter(system)
        systems.rename_emitter(system, handle, "Dust")
        systems.set_emitter_enabled(system, handle, False)
        current = systems.get_emitter_handle(system, handle.get_editor_property("id"))
        self.assertEqual(str(current.get_editor_property("name")), "Dust")
        self.assertFalse(current.get_editor_property("is_enabled"))
        self.assertEqual(current.get_editor_property("stateless_emitter"),
                         handle.get_editor_property("stateless_emitter"))
        systems.remove_emitter(system, current)
        self.assertEqual(len(systems.get_emitter_handles(system)), 0)

    def test_null_system_raises(self):
        for query in (self.api.systems.get_emitter_handles,
                      self.api.systems.get_system_spawn_script,
                      self.api.systems.get_system_update_script):
            with self.subTest(query=query.__name__), self.assertRaisesRegex(Exception, "No Niagara system"):
                query(None)

    def test_documented_ownership(self):
        self.assertIn("snapshots", self.api.systems.get_emitter_handles.__doc__)
        self.assertIn("not a copy", self.api.systems.get_system_spawn_script.__doc__)
        self.assertIn("not a copy", self.api.systems.get_system_update_script.__doc__)
        self.assertIn("request system compilation", unreal.NiagaraEditApiSystems.__doc__)


result = unittest.TextTestRunner(stream=sys.stdout, verbosity=2).run(
    unittest.defaultTestLoader.loadTestsFromTestCase(SystemInspectionApiTest))
if not result.wasSuccessful():
    raise RuntimeError("Niagara system inspection tests failed")
unreal.log("NIAGARA_SYSTEM_INSPECTION_PASSED")
