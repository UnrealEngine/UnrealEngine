// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Trace/Config.h"

#if TRACE_PRIVATE_MINIMAL_ENABLED

#include "Field.h"

namespace UE {
namespace Trace {
namespace Private {

////////////////////////////////////////////////////////////////////////////////
struct FEventInfo
{
	enum
	{
		Flag_None			= 0,
		Flag_Important		= 1 << 0,
		Flag_MaybeHasAux	= 1 << 1,
		Flag_NoSync			= 1 << 2,
		Flag_Definition8	= 1 << 3,
		Flag_Definition16	= 1 << 4,
		Flag_Definition32	= 1 << 5,
		Flag_Definition64	= 1 << 6,
		Flag_MaybeImportant	= 1 << 7,
		// Important events that are not stored in the important cache, so they are
		// not sent again on new connections unless their owner writes them again
		// (ex. in the on-connection callback). Available whether the cache is
		// enabled or not. Do not nest uncached events (e.g. emit another while writing a field)
		Flag_Uncached		= 1 << 8,

		DefinitionBits		= Flag_Definition8 | Flag_Definition16 | Flag_Definition32 | Flag_Definition64,
	};

	FLiteralName			LoggerName;
	FLiteralName			EventName;
	const FFieldDesc*		Fields;
	uint16					FieldCount;
	uint16					Flags;
};

////////////////////////////////////////////////////////////////////////////////
class FEventNode
{
public:
	struct FIter
	{
		const FEventNode*	GetNext();
		void*				Inner;
	};

	static FIter			Read();
	static FIter			ReadNew();
	static void				OnConnect();
	TRACELOG_API uint32		Initialize(const FEventInfo* InInfo);
	void					Describe() const;
	uint32					GetUid() const { return Uid; }

private:
	FEventNode*				Next;
	const FEventInfo*		Info;
	uint32					Uid;
};

} // namespace Private
} // namespace Trace
} // namespace UE

#else

// Since we use this type in macros we need
// provide an empty definition when trace is
// not enabled.
namespace UE::Trace::Private { struct FEventInfo {}; }

#endif // TRACE_PRIVATE_MINIMAL_ENABLED
