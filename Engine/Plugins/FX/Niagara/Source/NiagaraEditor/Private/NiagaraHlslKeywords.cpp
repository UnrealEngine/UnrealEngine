// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraHlslKeywords.h"

#include "NiagaraEditorSettings.h"

namespace UE::Niagara::Hlsl
{
	bool IsKeyword(FStringView Name)
	{
		// The translator's replacements don't cover these, as they only matter where a name is emitted next to an attribute.
		static const TCHAR* const AttributeKeywords[] =
		{
			TEXT("loop"), TEXT("unroll"), TEXT("branch"), TEXT("flatten"), TEXT("fastopt"), TEXT("forcecase"), TEXT("call"), TEXT("allow_uav_condition"),
			TEXT("LOOP"), TEXT("UNROLL"), TEXT("BRANCH"), TEXT("FLATTEN"), TEXT("NOINLINE"), TEXT("ALLOW_UAV_CONDITION"), TEXT("SNORM"), TEXT("UNORM"), TEXT("IOS"), TEXT("MAC")
		};
		for (const TCHAR* Keyword : AttributeKeywords)
		{
			if (Name.Equals(Keyword, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}

		// The map's own lookups ignore case, which would also refuse names like Sample and Texture.
		for (const TPair<FString, FString>& Replacement : GetDefault<UNiagaraEditorSettings>()->GetHLSLKeywordReplacementsMap())
		{
			if (Name.Equals(Replacement.Key, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}

		// Vector and matrix types such as float3 and float4x4.
		auto IsDimension = [](TCHAR Char) { return Char >= TEXT('1') && Char <= TEXT('4'); };
		for (const TCHAR* ScalarType : {TEXT("bool"), TEXT("int"), TEXT("uint"), TEXT("dword"), TEXT("half"), TEXT("float"), TEXT("double"), TEXT("min16float"), TEXT("min10float"), TEXT("min16int"), TEXT("min12int"), TEXT("min16uint")})
		{
			if (Name.StartsWith(ScalarType, ESearchCase::CaseSensitive))
			{
				const FStringView Dimensions = Name.RightChop(FCString::Strlen(ScalarType));
				if ((Dimensions.Len() == 1 && IsDimension(Dimensions[0]))
					|| (Dimensions.Len() == 3 && IsDimension(Dimensions[0]) && Dimensions[1] == TEXT('x') && IsDimension(Dimensions[2])))
				{
					return true;
				}
			}
		}
		return false;
	}
}
