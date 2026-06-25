// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "HAL/PlatformAffinity.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Threads.h"

namespace TraceServices
{

class FThreadProvider
	: public IThreadProvider
	, public IEditableThreadProvider
{
public:
	explicit FThreadProvider(IAnalysisSession& Session);
	virtual ~FThreadProvider();

	// IEditableThreadProvider
	virtual void AddThread(uint32 Id, const TCHAR* Name, EThreadPriority Priority) override;
	virtual void SetThreadName(uint32 Id, const TCHAR* Name) override;
	virtual void SetThreadGroup(uint32 Id, const TCHAR* GroupName) override;
	virtual void SetThreadPriority(uint32 Id, EThreadPriority Priority) override;
	virtual const IThreadProvider* GetReadProvider() const  override { return this; }

	void AddGameThread(uint32 Id);

	// IThreadProvider
	virtual uint64 GetModCount() const override { return ModCount; }
	virtual void EnumerateThreads(TFunctionRef<void(const FThreadInfo&)> Callback) const override;
	virtual const TCHAR* GetThreadName(uint32 ThreadId) const override;
	virtual const TCHAR* GetThreadGroup(uint32 ThreadId) const override;
	virtual EThreadPriority GetThreadPriority(uint32 ThreadId) const override;

private:
	struct FThreadInfoInternal
	{
		uint32 Id = 0;
		EThreadPriority Priority = TPri_Normal;
		const TCHAR* Name = TEXT("UnnamedThread");
		const TCHAR* GroupName = nullptr;
		int32 PrioritySortOrder = INT_MAX;
		uint32 GroupSortOrder = ~0u;
		bool operator<(const FThreadInfoInternal& Other) const;
	};

	void SortThreads();
	static int32 GetPrioritySortOrder(EThreadPriority ThreadPriority);
	static uint32 GetGroupSortOrder(const TCHAR* GroupName);

	void SetThreadNameInternal(FThreadInfoInternal& Thread, const TCHAR* Name);
	void SetThreadGroupInternal(FThreadInfoInternal& Thread, const TCHAR* GroupName);
	void SetThreadPriorityInternal(FThreadInfoInternal& Thread, EThreadPriority Priority);

	IAnalysisSession& Session;
	uint64 ModCount = 0;
	TMap<uint32, FThreadInfoInternal*> ThreadMap;
	TArray<FThreadInfoInternal*> SortedThreads;
};

} // namespace TraceServices
