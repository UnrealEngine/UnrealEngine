// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsApp.h"

namespace UE::ControlRigEditor
{
FConstraintsApp::FConstraintsApp(const FConstraintsAppArgs& InArgs)
	: ViewModels(InArgs.EditMode, InArgs.SelectionViewModel)
	, CommandBinder(ViewModels)
	, Views(ViewModels)
{}
}
