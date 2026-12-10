// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplFormatter.h"

namespace Formatter
{

	static const FFmt_Element Static_Fmt_Child = FFmt_Element(FFmt_Child());
	static const FFmt_Element Static_Fmt_ChildRun = FFmt_Element(FFmt_Child::Run());

	FFmt_Override& FFmt_Override::AddOverride(Verse::Vst::NodeType NodeType)
	{
		TypesToMatch.Add(NodeType);
		return *this;
	}

	bool FFmt_Override::ShouldOverride(Verse::Vst::NodeType InType) const
	{
		const int32 NumChoices = TypesToMatch.Num();
		for (int32 i = 0; i < NumChoices; ++i)
		{
			if (TypesToMatch[i] == InType)
			{
				return true;
			}
		}
		return false;
	}
}
