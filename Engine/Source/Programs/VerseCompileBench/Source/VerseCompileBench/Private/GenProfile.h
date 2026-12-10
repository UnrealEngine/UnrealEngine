// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

// Scale and construct-mix knobs for the generated project. A profile is a reproducible recipe: same
// profile + same seed => identical project. Graph knobs size the package DAG; content knobs size and 
// enrich each package's source.
struct FGenProfile
{
	const TCHAR* Name = TEXT("graph-only");

	// Graph shape (package counts per tier).
	int32 NumVniBase = 60;
	int32 NumVniUpper = 40;
	int32 NumAssetPackages = 50;
	int32 NumUserCore = 10;
	int32 NumUserMid = 20;
	int32 NumUserLeaf = 20;

	// Content (per user/vni package). FilesPerPackage splits definitions across multiple .verse files;
	// submodule nesting depth mirrors a real project's directory tree.
	int32 FilesPerPackage = 1;
	int32 DefsPerFile = 1;
	int32 MethodsPerClass = 2;         // extra methods per rich class (beyond Compute): scales lines/funcdefs without adding classes
	int32 MaxSubmoduleDepth = 0;
	int32 InterfacesPerFileX100 = 0;   // per-file count x100 (100 = one per file on average): interface+impl clusters
	int32 StructsPerFileX100 = 0;      // per-file count x100 (100 = one per file on average): struct definitions
	int32 EnumsPerFileX100 = 0;        // per-file count x100 (100 = one per file on average): enum definitions
	int32 LocalizesPerFileX100 = 0;    // per-file count x100 (100 = one per file on average): <localizes> messages
	int32 EditablesPerFileX100 = 0;    // per-file count x100 (100 = one per file on average): @editable members
	bool bRichBodies = false;          // later task: emit control flow / options / maps instead of {}
};

// Returns the named preset, or the graph-only default if Name is unknown.
inline FGenProfile GetGenProfile(const FString& Name)
{
	FGenProfile Small;
	Small.Name = TEXT("small");
	Small.NumVniBase = 6; Small.NumVniUpper = 4; Small.NumAssetPackages = 2;
	Small.NumUserCore = 3; Small.NumUserMid = 4; Small.NumUserLeaf = 4;
	Small.FilesPerPackage = 2; Small.DefsPerFile = 3; Small.MaxSubmoduleDepth = 1;
	Small.InterfacesPerFileX100 = 20; Small.LocalizesPerFileX100 = 60; Small.EditablesPerFileX100 = 50;
	Small.StructsPerFileX100 = 40; Small.EnumsPerFileX100 = 30;
	Small.bRichBodies = true;

	FGenProfile Module;
	Module.Name = TEXT("module");
	// A real large internal game module: ~300 files, ~900 classes, nested submodules.
	Module.NumVniBase = 20; Module.NumVniUpper = 10; Module.NumAssetPackages = 6;
	Module.NumUserCore = 8; Module.NumUserMid = 16; Module.NumUserLeaf = 16;
	Module.FilesPerPackage = 4; Module.DefsPerFile = 2; Module.MethodsPerClass = 6; Module.MaxSubmoduleDepth = 4;
	Module.InterfacesPerFileX100 = 7; Module.LocalizesPerFileX100 = 30; Module.EditablesPerFileX100 = 100;
	Module.StructsPerFileX100 = 16; Module.EnumsPerFileX100 = 10;
	Module.bRichBodies = true;

	FGenProfile Game = Module;              // Multi-module: ~4x the module scale.
	Game.Name = TEXT("game");
	Game.NumVniBase = 60; Game.NumVniUpper = 40; Game.NumAssetPackages = 20;
	Game.NumUserCore = 30; Game.NumUserMid = 70; Game.NumUserLeaf = 70;

	if (Name == TEXT("small")) { return Small; }
	if (Name == TEXT("module")) { return Module; }
	if (Name == TEXT("game")) { return Game; }
	return FGenProfile{};                   // graph-only
}
