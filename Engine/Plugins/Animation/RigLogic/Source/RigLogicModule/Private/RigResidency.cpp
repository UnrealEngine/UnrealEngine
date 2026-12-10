// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigResidency.h"

#include "DNA.h"

FRigResidencyClaim::~FRigResidencyClaim()
{
	Reset();
}

FRigResidencyClaim::FRigResidencyClaim(const FRigResidencyClaim& Other)
{
	(void)Other;
}

FRigResidencyClaim& FRigResidencyClaim::operator=(const FRigResidencyClaim& Other)
{
	(void)Other;
	Reset();
	return *this;
}

FRigResidencyClaim::FRigResidencyClaim(FRigResidencyClaim&& Other) noexcept
	: Handle(Other.Handle)
	, RequestedLODs(Other.RequestedLODs)
{
	Other.Handle.Reset();
}

FRigResidencyClaim& FRigResidencyClaim::operator=(FRigResidencyClaim&& Other) noexcept
{
	if (this != &Other)
	{
		Reset();
		Handle = Other.Handle;
		RequestedLODs = Other.RequestedLODs;
		Other.Handle.Reset();
	}
	return *this;
}

void FRigResidencyClaim::Update(UDNA* DNA, const FRigResidencyRequest& Request)
{
	if (DNA == nullptr || Request.IsEmpty())
	{
		Reset();
		return;
	}

	if (Handle.IsValid() && Handle.Issuer.Get() == DNA && RequestedLODs == Request)
	{
		return;
	}

	Reset();
	Handle = DNA->GetResidency().Request(Request);
	RequestedLODs = Request;
}

void FRigResidencyClaim::Revalidate()
{
	UDNA* Issuer = Handle.Issuer.Get();
	if (!Handle.IsValid() || Issuer == nullptr)
	{
		Handle.Reset();
		return;
	}

	if (!Issuer->GetResidency().IsHandleHeld(Handle))
	{
		Handle = Issuer->GetResidency().Request(RequestedLODs);
	}
}

void FRigResidencyClaim::Reset(bool bImmediate)
{
	if (UDNA* Issuer = Handle.Issuer.Get())
	{
		Issuer->GetResidency().Release(Handle, bImmediate);
	}
	Handle.Reset();
}

bool FRigResidencyClaim::IsValid() const
{
	return Handle.IsValid() && Handle.Issuer.IsValid();
}

UDNA* FRigResidencyClaim::GetDNA() const
{
	return Handle.Issuer.Get();
}
