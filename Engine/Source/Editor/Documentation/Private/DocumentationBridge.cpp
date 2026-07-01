// Copyright Epic Games, Inc. All Rights Reserved.

#include "IDocumentationBridge.h"

namespace
{
	IDocumentationBridge* GDocumentationBridge = nullptr;
}

void IDocumentationBridge::Set(IDocumentationBridge* InBridge)
{
	GDocumentationBridge = InBridge;
}

IDocumentationBridge* IDocumentationBridge::Get()
{
	return GDocumentationBridge;
}
