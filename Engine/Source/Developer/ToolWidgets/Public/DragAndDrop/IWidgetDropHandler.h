// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/Reply.h"

struct FGeometry;
class  FDragDropEvent;
class  FDragDropOperation;

namespace UE::Editor
{

/** Interface that can be used to encapsulate drag&drop behavior. */
UE_EXPERIMENTAL(5.7, "Experimental introduction to add common behavior to specific widgets. Prone to change.")
class IWidgetDropHandler
{
public:
	virtual ~IWidgetDropHandler() = default;

	virtual bool   OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent) = 0;
	virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent) = 0;
	virtual bool   OnDragLeave(const FDragDropEvent& InputEvent) = 0;
	virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent) = 0;

	virtual FDragDropOperation* GetCurrentOperation() const = 0;
	bool IsInOperation() const { return GetCurrentOperation() != nullptr; }
};

}
