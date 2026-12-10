# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Run with UnrealEditor-Cmd -run=pythonscript -script=<this file>.

The normal run saves a uniquely named asset and logs its path. Run again with
--reload=<asset path> inside the quoted -script value to verify persistence
in a fresh process and remove it: -script="<this file> --reload=<asset path>".
"""

import gc
import sys
import unittest
import uuid

import unreal


class UserParameterApiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem)
        cls.parameters = cls.api.user_parameters
        cls.literals = cls.api.literals
        cls.folder = "/Game/Automation/NiagaraEditApi_" + uuid.uuid4().hex
        factory = unreal.NiagaraSystemFactoryNew()
        cls.system = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            "NS_UserParameters", cls.folder, unreal.NiagaraSystem, factory
        )
        if cls.system is None:
            raise RuntimeError("Could not create the User parameter fixture")

    def variable(self, name, value):
        return unreal.NiagaraVariableDescriptor(name="User." + name, type=value.type)

    def test_user_parameter_lifecycle(self):
        parameters, values, system = self.parameters, self.literals, self.system
        initial = values.make_float(1.0)
        variable = self.variable("Lifecycle", initial)
        with self.assertRaises(Exception):
            parameters.set_user_parameter(system, variable, initial)
        parameters.create_user_parameter(system, variable, initial)
        with self.assertRaises(Exception):
            parameters.create_user_parameter(system, variable, initial)
        with self.assertRaises(Exception):
            parameters.set_user_parameter(system, variable, values.make_int(2))
        with self.assertRaises(Exception):
            parameters.set_user_parameter(system, variable, unreal.NiagaraLiteral())
        parameters.set_user_parameter(system, variable, values.make_float(2.5))
        renamed = parameters.rename_user_parameter(system, variable, "User.Renamed")
        self.assertEqual(values.get_float(parameters.get_user_parameter(system, renamed)), 2.5)
        with self.assertRaises(Exception):
            parameters.get_user_parameter(system, variable)
        parameters.remove_user_parameter(system, renamed)
        with self.assertRaises(Exception):
            parameters.get_user_parameter(system, renamed)

    def test_exact_names_and_short_name_collisions(self):
        parameters, values, system = self.parameters, self.literals, self.system
        initial = values.make_float(7.0)
        short = self.variable("Rate", initial)
        nested = self.variable("User.Rate", initial)
        other = self.variable("Group.Other", initial)
        parameters.create_user_parameter(system, nested, initial)
        parameters.create_user_parameter(system, other, initial)
        with self.assertRaises(Exception):
            parameters.get_user_parameter(system, short)
        with self.assertRaises(Exception):
            parameters.set_user_parameter(system, short, values.make_float(8.0))
        with self.assertRaises(Exception):
            parameters.rename_user_parameter(system, short, "User.Wrong")
        with self.assertRaises(Exception):
            parameters.remove_user_parameter(system, short)
        with self.assertRaises(Exception):
            parameters.create_user_parameter(system, short, values.make_float(9.0))
        with self.assertRaises(Exception):
            parameters.rename_user_parameter(system, other, short.name)
        self.assertEqual(values.get_float(parameters.get_user_parameter(system, nested)), 7.0)
        parameters.remove_user_parameter(system, nested)
        parameters.create_user_parameter(system, short, initial)
        with self.assertRaises(Exception):
            parameters.create_user_parameter(system, nested, initial)
        with self.assertRaises(Exception):
            parameters.rename_user_parameter(system, other, nested.name)
        for name in ("Group..Rate", "Group.", "Group. \t .Rate"):
            malformed = self.variable(name, initial)
            with self.assertRaises(Exception):
                parameters.create_user_parameter(system, malformed, initial)
            with self.assertRaises(Exception):
                parameters.rename_user_parameter(system, other, malformed.name)
        self.assertEqual(values.get_float(parameters.get_user_parameter(system, short)), 7.0)
        self.assertEqual(values.get_float(parameters.get_user_parameter(system, other)), 7.0)
        parameters.remove_user_parameter(system, short)
        parameters.remove_user_parameter(system, other)

    def test_static_descriptor_rejection(self):
        parameters, values, system = self.parameters, self.literals, self.system
        initial = values.make_int(7)
        variable = self.variable("ExactType", initial)
        parameters.create_user_parameter(system, variable, initial)
        wrong_type = unreal.NiagaraTypeDescriptor(
            class_struct_or_enum=initial.type.class_struct_or_enum, is_static=True
        )
        wrong = unreal.NiagaraVariableDescriptor(name=variable.name, type=wrong_type)
        with self.assertRaises(Exception):
            parameters.get_user_parameter(system, wrong)
        with self.assertRaises(Exception):
            parameters.set_user_parameter(system, wrong, initial)
        with self.assertRaises(Exception):
            parameters.rename_user_parameter(system, wrong, "User.WrongType")
        with self.assertRaises(Exception):
            parameters.remove_user_parameter(system, wrong)
        self.assertEqual(values.get_int(parameters.get_user_parameter(system, variable)), 7)
        parameters.remove_user_parameter(system, variable)

    def test_reflected_documentation_and_ownership(self):
        self.assertIn("detached", self.parameters.get_user_parameter.__doc__.lower())
        self.assertIn("niagara", unreal.NiagaraLiteral.__doc__.lower())
        source = unreal.new_object(unreal.load_class(None, "/Script/Niagara.NiagaraDataInterfaceVectorField"))
        value = self.literals.make_data_interface(source)
        variable = self.variable("Field", value)
        self.parameters.create_user_parameter(self.system, variable, value)
        first = self.literals.get_data_interface(
            self.parameters.get_user_parameter(self.system, variable)
        )
        second = self.literals.get_data_interface(
            self.parameters.get_user_parameter(self.system, variable)
        )
        self.assertNotEqual(source, first)
        self.assertNotEqual(first, second)
        retained = self.parameters.get_user_parameter(self.system, variable)
        del source, value, first, second
        gc.collect()
        unreal.collect_garbage()
        self.assertIsNotNone(self.literals.get_data_interface(retained))
        self.parameters.set_user_parameter(self.system, variable, retained)
        self.parameters.remove_user_parameter(self.system, variable)

    @classmethod
    def save_for_reload(cls):
        value = cls.literals.make_position(unreal.Vector(1000000000.125, -2.25, 3.5))
        variable = unreal.NiagaraVariableDescriptor(name="User.PositionToRename", type=value.type)
        cls.parameters.create_user_parameter(cls.system, variable, value)
        renamed = cls.parameters.rename_user_parameter(cls.system, variable, "User.PersistentPosition")
        actual = cls.literals.get_position(cls.parameters.get_user_parameter(cls.system, renamed))
        if actual != cls.literals.get_position(value):
            raise RuntimeError("Authored position changed during rename")
        if not unreal.EditorAssetLibrary.save_loaded_asset(cls.system):
            raise RuntimeError("Could not save the persistence fixture")
        unreal.log("NIAGARA_USER_API_SAVED=" + cls.system.get_path_name())


def reload_and_cleanup(asset_path):
    api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem)
    system = unreal.load_asset(asset_path)
    if system is None:
        raise RuntimeError("Saved fixture did not load")
    value = api.literals.make_position(unreal.Vector(1000000000.125, -2.25, 3.5))
    variable = unreal.NiagaraVariableDescriptor(name="User.PersistentPosition", type=value.type)
    actual = api.literals.get_position(api.user_parameters.get_user_parameter(system, variable))
    expected = api.literals.get_position(value)
    if actual != expected:
        raise RuntimeError("Authored position changed across save/reload")
    if not asset_path.startswith("/Game/Automation/NiagaraEditApi_"):
        raise RuntimeError("Refusing to remove an asset outside the test fixture path")
    del system
    gc.collect()
    if not unreal.EditorAssetLibrary.delete_asset(asset_path):
        raise RuntimeError("Could not remove the persistence fixture")
    unreal.log("NIAGARA_USER_API_RELOAD_PASSED")


if __name__ == "__main__":
    reload_paths = [arg.split("=", 1)[1] for arg in sys.argv[1:] if arg.startswith("--reload=")]
    if reload_paths:
        reload_and_cleanup(reload_paths[0])
    else:
        result = unittest.TextTestRunner(stream=sys.stdout, verbosity=2).run(
            unittest.defaultTestLoader.loadTestsFromTestCase(UserParameterApiTest)
        )
        if not result.wasSuccessful():
            raise RuntimeError("Niagara User parameter API smoke tests failed")
        UserParameterApiTest.save_for_reload()
        unreal.log("NIAGARA_USER_API_SMOKE_PASSED")
