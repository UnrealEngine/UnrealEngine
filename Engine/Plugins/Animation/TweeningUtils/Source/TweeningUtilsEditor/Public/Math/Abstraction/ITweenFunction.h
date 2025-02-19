// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::TweeningUtils { struct FKeyBlendInfo; }

namespace UE::TweeningUtilsEditor
{

/** Abstracts tweening functions. This is useful for maintaining generic UI but support adding custom functions from external modules. */
class ITweenFunction
{
public:

	/** @return The result of combining FKeyBlendInfo::CurrentValue and FKeyBlendInfo::BlendValue according to this function. */
	virtual double Blend(const TweeningUtils::FKeyBlendInfo& InBlendInfo) const = 0;

	virtual ~ITweenFunction() = default;
};
}