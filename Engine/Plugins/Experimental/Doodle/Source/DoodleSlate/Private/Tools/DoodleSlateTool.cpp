// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateTool.h"

namespace UE::Doodle
{

bool FSlateTool::IsValid() const
{
	return Impl.IsValid();
}

bool FSlateTool::IsActive() const
{
	return bActive;
}

void FSlateTool::Start(const FSlateToolContext& InContext, const FSlateToolSettings& InToolSettings)
{
	if (!bActive && Impl.IsValid())
	{
		bActive = true;
		Impl->Start(InContext, InToolSettings);
	}
}

void FSlateTool::Update(const FSlateToolContext& InContext)
{
	if (bActive && Impl.IsValid())
	{
		Impl->Update(InContext);
	}
}

void FSlateTool::Commit(const FSlateToolContext& InContext)
{
	if (bActive && Impl.IsValid())
	{
		Impl->Commit(InContext);
	}
}

void FSlateTool::End()
{
	if (bActive && Impl.IsValid())
	{
		bActive = false;
		Impl->End();
	}
}

} // UE::Doodle
