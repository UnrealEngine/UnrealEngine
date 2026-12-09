// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/Auth.h"
#include "Online/OnlineMeta.h"

typedef struct EOS_EpicAccountIdDetails* EOS_EpicAccountId;

namespace UE::Online {

struct FAuthGetExternalAuthTokenImpl
{
	static constexpr TCHAR Name[] = TEXT("GetExternalAuthTokenImpl");

	struct Params
	{
		EOS_EpicAccountId EpicAccountId = nullptr;
	};

	struct Result
	{
		FExternalAuthToken Token;
	};
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FAuthGetExternalAuthTokenImpl::Params)
	ONLINE_STRUCT_FIELD(FAuthGetExternalAuthTokenImpl::Params, EpicAccountId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FAuthGetExternalAuthTokenImpl::Result)
	ONLINE_STRUCT_FIELD(FAuthGetExternalAuthTokenImpl::Result, Token)
END_ONLINE_STRUCT_META()

/* Meta */ }

/* UE::Online */ }
