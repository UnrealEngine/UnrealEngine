# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Define a public module and module alias to test digest generation for the module alias.
ModuleToBeAliased<public> := module:
    Magic<public>:int=1234567
ModuleAlias<public> := import(/Verse.org/Tests/VerseTestScriptCmd/ModuleToBeAliased)