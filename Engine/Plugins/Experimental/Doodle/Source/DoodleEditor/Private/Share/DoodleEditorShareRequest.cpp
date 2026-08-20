// Copyright Epic Games, Inc. All Rights Reserved.

#include "Share/DoodleEditorShareRequest.h"
#include "DoodleEditorToolboxContext.h"

namespace UE::Doodle
{

FShareRequest::FShareRequest(const UDoodleEditorToolboxContext* InContext)
	: Context(InContext)
{
}

const UDoodleEditorToolboxContext* FShareRequest::GetContext() const
{
	return Context;
}

} // UE::Doodle
