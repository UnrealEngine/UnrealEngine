// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

class FName;
class SDMMaterialComponentEditor;
class SWidget;
class UObject;
struct FDMPropertyHandle;

class IDMWidgetLibrary
{
public:
	DYNAMICMATERIALEDITOR_API static IDMWidgetLibrary& Get();

	// Creates a DM property handle for use in the details panel section of the Material Designer
	virtual FDMPropertyHandle GetPropertyHandle(const SWidget* InOwningWidget, UObject* InObject, FName InPropertyName) = 0;

	virtual FDMPropertyHandle GetPropertyHandle(const SDMMaterialComponentEditor* InOwningWidget, UObject* InObject, FName InPropertyName) = 0;
};
