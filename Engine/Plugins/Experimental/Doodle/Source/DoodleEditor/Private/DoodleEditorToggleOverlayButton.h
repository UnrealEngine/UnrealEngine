// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FToolMenuSection;

namespace UE::Doodle
{

struct FToggleOverlayButtonArgs;

/** Adds the button that toggles a doodle overlay to a toolbar section. It is the same button MakeToggleOverlayButton makes. */
void AddToggleOverlayButton(FToolMenuSection& InSection, const FToggleOverlayButtonArgs& InArgs);

} // UE::Doodle
