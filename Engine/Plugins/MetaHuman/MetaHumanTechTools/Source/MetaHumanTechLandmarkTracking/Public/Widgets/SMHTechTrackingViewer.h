// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SMHTechContourViewer.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

/** Tracking viewer with an edit-completion hook after mouse-up applies the final drag position and updates dense points. */
class SMHTechTrackingViewer : public SMHTechContourViewer
{
public:
	UE_API void Construct(const FArguments& InArgs);

	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	FSimpleDelegate OnEditCompleted;

	UE_API virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& Event) override;

	UE_API void CancelEditing();

	UE_API void SetControlSize(float Size);
};

#undef UE_API
