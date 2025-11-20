// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingApp.h"

#include "Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FSandboxedEditingApp::FSandboxedEditingApp()
	: SandboxViewModel(MakeShared<FSandboxSystemModel>())
	, StatusBarFeature(SandboxViewModel)
{}
}
