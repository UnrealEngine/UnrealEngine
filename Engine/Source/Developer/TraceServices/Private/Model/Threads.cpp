// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraceServices/Model/Threads.h"
#include "Model/ThreadsPrivate.h"

#include "AnalysisServicePrivate.h"
#include "Common/StringStore.h"
#include "Misc/ScopeLock.h"

namespace TraceServices
{

FThreadProvider::FThreadProvider(IAnalysisSession& InSession)
	: Session(InSession)
{
}

FThreadProvider::~FThreadProvider()
{
	for (FThreadInfoInternal* Thread : SortedThreads)
	{
		delete Thread;
	}
	SortedThreads.Reset();
	ThreadMap.Reset();
}

void FThreadProvider::AddGameThread(uint32 Id)
{
	AddThread(Id, TEXT("GameThread"), TPri_Normal);
}

void FThreadProvider::AddThread(uint32 Id, const TCHAR* Name, EThreadPriority Priority)
{
	Session.WriteAccessCheck();

	FThreadInfoInternal* ThreadInfo = nullptr;
	if (!ThreadMap.Contains(Id))
	{
		ThreadInfo = new FThreadInfoInternal();
		ThreadInfo->Id = Id;
		SortedThreads.Add(ThreadInfo);
		ThreadMap.Add(Id, ThreadInfo);
	}
	else
	{
		ThreadInfo = ThreadMap[Id];
	}
	check(ThreadInfo != nullptr);

	SetThreadNameInternal(*ThreadInfo, Name);
	SetThreadPriorityInternal(*ThreadInfo, Priority);

	SortThreads();
	++ModCount;
}

void FThreadProvider::SetThreadName(uint32 Id, const TCHAR* Name)
{
	Session.WriteAccessCheck();

	if (!ThreadMap.Contains(Id))
	{
		return;
	}

	SetThreadNameInternal(*ThreadMap[Id], Name);

	SortThreads();
	++ModCount;
}

void FThreadProvider::SetThreadNameInternal(FThreadInfoInternal& Thread, const TCHAR* Name)
{
	if (!Name || (Name[0] == 0))
	{
		return;
	}

	Thread.Name = Session.StoreString(Name);

	// Assign a group automatically to some known threads, based on the thread's name prefix.
	const FStringView GroupNameMap[] =
	{
		// Thread Name Prefix			Group Name
		TEXTVIEW("GameThread"),			TEXTVIEW("GameThread"),
		TEXTVIEW("RenderThread"),		TEXTVIEW("Render"),
		TEXTVIEW("RHI"),				TEXTVIEW("Render"),
		TEXTVIEW("Foreground Worker"),	TEXTVIEW("Foreground Workers"),
		TEXTVIEW("Background Worker"),	TEXTVIEW("Background Workers"),
		TEXTVIEW("FAsyncWriter"),		TEXTVIEW("FAsyncWriter Threads"),
		TEXTVIEW("Audio"),				TEXTVIEW("Audio Threads"),
	};
	constexpr int32 GroupNameCount = UE_ARRAY_COUNT(GroupNameMap);
	for (int32 Index = 0; Index < GroupNameCount; Index += 2)
	{
		const FStringView& ThreadName = GroupNameMap[Index];
		if (!FCString::Strncmp(Thread.Name, ThreadName.GetData(), ThreadName.Len()))
		{
			const TCHAR* GroupName = Session.StoreString(GroupNameMap[Index + 1]);
			SetThreadGroupInternal(Thread, GroupName);
			break;
		}
	}
	if (Thread.GroupName == nullptr)
	{
		const TCHAR* GroupName = Session.StoreString(TEXT("Other Threads"));
		SetThreadGroupInternal(Thread, GroupName);
	}
}

void FThreadProvider::SetThreadGroup(uint32 Id, const TCHAR* GroupName)
{
	Session.WriteAccessCheck();

	if (!ThreadMap.Contains(Id))
	{
		return;
	}

	SetThreadGroupInternal(*ThreadMap[Id], GroupName);

	SortThreads();
	++ModCount;
}

void FThreadProvider::SetThreadGroupInternal(FThreadInfoInternal& Thread, const TCHAR* GroupName)
{
	Thread.GroupName = Session.StoreString(GroupName);
	Thread.GroupSortOrder = GetGroupSortOrder(Thread.GroupName);
}

void FThreadProvider::SetThreadPriority(uint32 Id, EThreadPriority Priority)
{
	Session.WriteAccessCheck();

	if (!ThreadMap.Contains(Id))
	{
		return;
	}

	SetThreadPriorityInternal(*ThreadMap[Id], Priority);

	SortThreads();
	++ModCount;
}

void FThreadProvider::SetThreadPriorityInternal(FThreadInfoInternal& Thread, EThreadPriority Priority)
{
	Thread.Priority = Priority;
	Thread.PrioritySortOrder = GetPrioritySortOrder(Priority);
}

void FThreadProvider::EnumerateThreads(TFunctionRef<void(const FThreadInfo &)> Callback) const
{
	Session.ReadAccessCheck();

	for (const FThreadInfoInternal* Thread : SortedThreads)
	{
		FThreadInfo ThreadInfo;
		ThreadInfo.Id = Thread->Id;
		ThreadInfo.Priority = Thread->Priority;
		ThreadInfo.Name = Thread->Name;
		ThreadInfo.GroupName = Thread->GroupName;
		Callback(ThreadInfo);
	}
}

const TCHAR* FThreadProvider::GetThreadName(uint32 ThreadId) const
{
	Session.ReadAccessCheck();

	const FThreadInfoInternal* const* FindIt = ThreadMap.Find(ThreadId);
	if (!FindIt)
	{
		return TEXT("");
	}
	return (*FindIt)->Name;
}

const TCHAR* FThreadProvider::GetThreadGroup(uint32 ThreadId) const
{
	Session.ReadAccessCheck();

	const FThreadInfoInternal* const* FindIt = ThreadMap.Find(ThreadId);
	if (!FindIt)
	{
		return nullptr;
	}
	return (*FindIt)->GroupName;
}

EThreadPriority FThreadProvider::GetThreadPriority(uint32 ThreadId) const
{
	Session.ReadAccessCheck();

	const FThreadInfoInternal* const* FindIt = ThreadMap.Find(ThreadId);
	if (!FindIt)
	{
		return TPri_Normal;
	}
	return (*FindIt)->Priority;
}

void FThreadProvider::SortThreads()
{
	Algo::SortBy(SortedThreads, [](const FThreadInfoInternal* In) -> const FThreadInfoInternal&
	{
		return *In;
	});
}

uint32 FThreadProvider::GetGroupSortOrder(const TCHAR* GroupName)
{
	if (!GroupName)
	{
		return uint32(-1);
	}

	// Predefined sorted order of thread groups.
	const TCHAR* SortedGroups[] =
	{
		TEXT("GameThread"),
		TEXT("Render"),
		TEXT("AsyncLoading"),
		TEXT("FAsyncWriter Threads"),
		TEXT("TaskGraphHigh"),
		TEXT("TaskGraphNormal"),
		TEXT("TaskGraphLow"),
		TEXT("LargeThreadPool"),
		TEXT("ThreadPool"),
		TEXT("BackgroundThreadPool"),
		TEXT("Background Workers"),
		TEXT("Foreground Workers"),
		TEXT("IOThreadPool"),
		TEXT("Audio Threads"),
	};
	constexpr uint32 SortedGroupsCount = UE_ARRAY_COUNT(SortedGroups);
	for (uint32 Index = 0; Index < SortedGroupsCount; ++Index)
	{
		if (!FCString::Strcmp(GroupName, SortedGroups[Index]))
		{
			return Index;
		}
	}

	return SortedGroupsCount + FCrc::Strihash_DEPRECATED(GroupName);
}

int32 FThreadProvider::GetPrioritySortOrder(EThreadPriority ThreadPriority)
{
	switch (ThreadPriority)
	{
	case TPri_TimeCritical:
		return 0;
	case TPri_Highest:
		return 1;
	case TPri_AboveNormal:
		return 2;
	case TPri_Normal:
		return 3;
	case TPri_SlightlyBelowNormal:
		return 4;
	case TPri_BelowNormal:
		return 5;
	case TPri_Lowest:
		return 6;
	default:
		return int32(ThreadPriority);
	}
}

bool FThreadProvider::FThreadInfoInternal::operator<(const FThreadInfoInternal& Other) const
{
	if (GroupSortOrder == Other.GroupSortOrder)
	{
		if (PrioritySortOrder == Other.PrioritySortOrder)
		{
			return FCString::Strcmp(Name, Other.Name) < 0;
		}
		return PrioritySortOrder < Other.PrioritySortOrder;
	}
	return GroupSortOrder < Other.GroupSortOrder;
}

FName GetThreadProviderName()
{
	static const FName Name("ThreadProvider");
	return Name;
}

const IThreadProvider& ReadThreadProvider(const IAnalysisSession& Session)
{
	return *Session.ReadProvider<IThreadProvider>(GetThreadProviderName());
}

IEditableThreadProvider& EditThreadProvider(IAnalysisSession& Session)
{
	return *Session.EditProvider<IEditableThreadProvider>(GetThreadProviderName());
}

} // namespace TraceServices
