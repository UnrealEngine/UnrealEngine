// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingApp.h"

#include "Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FSandboxedEditingApp::FSandboxedEditingApp()
	: SandboxModel(MakeShared<FSandboxSystemModel>())
	, StatusBarFeature(SandboxModel)
	, BrowserFeature(SandboxModel)
{}
}
