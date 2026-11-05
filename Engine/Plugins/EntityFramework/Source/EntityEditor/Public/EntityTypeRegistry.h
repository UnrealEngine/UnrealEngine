// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseClassTypeRegistry.h"

struct FEntityTypeRegistry : public FVerseClassTypeRegistry
{
	ENTITYEDITOR_API static FEntityTypeRegistry& Get();

	virtual TNotNull<UClass*> GetClassToTrack() override;

private:
	FEntityTypeRegistry() = default;
	virtual ~FEntityTypeRegistry() override = default;
};

struct FEntityComponentTypeRegistry : public FVerseClassTypeRegistry
{
	static ENTITYEDITOR_API FEntityComponentTypeRegistry& Get();

	virtual TNotNull<UClass*> GetClassToTrack() override;

protected:
	virtual bool ShouldAllowAbstractClass(const UClass* VerseClass) const override;

private:
	FEntityComponentTypeRegistry() = default;
	virtual ~FEntityComponentTypeRegistry() override = default;
};
