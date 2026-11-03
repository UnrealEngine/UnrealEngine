// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Share/DoodleEditorShareTarget.h"

namespace UE::Doodle
{

/** Saves the drawing to a new World Bookmark */
class FShareTargetWorldBookmark : public IShareTarget
{
public:
	//~ Begin IShareTarget
	virtual FShareTargetMetadata GetMetadata() const override;
	virtual bool IsCompatible(const FShareRequest& InRequest) const override;
	virtual bool Share(const FShareRequest& InRequest) override;
	//~ End IShareTarget
};

} // UE::Doodle
