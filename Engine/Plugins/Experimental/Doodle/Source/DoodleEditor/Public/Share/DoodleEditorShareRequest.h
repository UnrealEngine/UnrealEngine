// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"

#define UE_API DOODLEEDITOR_API

namespace UE::Doodle
{

class UDoodleEditorToolboxContext;

/** Holds information on the doodle drawing being shared through its context */
struct FShareRequest
{
	explicit FShareRequest(const UDoodleEditorToolboxContext* InContext);

	UE_API const UDoodleEditorToolboxContext* GetContext() const;

private:
	TObjectPtr<const UDoodleEditorToolboxContext> Context;
};

} // UE::Doodle

#undef UE_API
