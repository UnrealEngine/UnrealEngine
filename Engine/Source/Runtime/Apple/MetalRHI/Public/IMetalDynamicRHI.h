// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "RHI.h"

struct IMetalDynamicRHI : public FDynamicRHI
{
	virtual ERHIInterfaceType GetInterfaceType() const override final
	{
		return ERHIInterfaceType::Metal;
	}
};

inline bool IsRHIMetal()
{
	return GDynamicRHI != nullptr && GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::Metal;
}

inline IMetalDynamicRHI* GetIMetalDynamicRHI()
{
	check(GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::Metal);
	return GetDynamicRHI<IMetalDynamicRHI>();
}

