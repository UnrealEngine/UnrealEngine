// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include <type_traits>
#include <utility>

namespace AutoRTFM
{

// An object wrapper that will ensure the copy constructor, move constructor,
// copy assignment, move assignment and destructor are all called in the open.
// This can be used to wrap a lambda capture if it is known that it safe and
// more optimal to copy, move & destruct the object in the open.
//
// For example - it may be safe to wrap a shared pointer with a TOpenWrapper
// when capturing for use by AutoRTFM::OnCommit() or AutoRTFM::OnAbort(), as
// the AutoRTFM::TTask destructor will be called regardless of a transactional
// failure or commit. This may be preferable to capturing the unwrapped shared
// pointer as we can avoid costly closed transactional logic to ensure the
// count is restored on failure:
//    AutoRTFM::OnCommit([WrappedSharedPtr = AutoRTFM::TOpenWrapper{MySharedPtr}]
//    {
//        WrappedSharedPtr.Object->DoSomething();
//    });
template <typename ObjectType>
class AUTORTFM_OPEN TOpenWrapper final
{
public:
	ObjectType Object;

	// Constructs the wrapped object in place from Args. This is constrained so
	// that it never takes part in copying or moving a TOpenWrapper, which would
	// otherwise be a better match than the copy and move constructors below and
	// would try to construct the wrapped object from a wrapper.
	template <typename... ARGS,
		typename = std::enable_if_t<!(sizeof...(ARGS) == 1 && (std::is_same_v<TOpenWrapper, std::decay_t<ARGS>> && ...))>>
	TOpenWrapper(ARGS&&... Args) : Object{std::forward<ARGS>(Args)...}
	{
	}

	TOpenWrapper(const TOpenWrapper&) = default;
	TOpenWrapper(TOpenWrapper&&) = default;
	TOpenWrapper& operator=(const TOpenWrapper&) = default;
	TOpenWrapper& operator=(TOpenWrapper&&) = default;
	TOpenWrapper(const ObjectType& Value) : Object{Value} {}
	TOpenWrapper(ObjectType&& Value) : Object{std::move(Value)} {}
	~TOpenWrapper() = default;
};

}
