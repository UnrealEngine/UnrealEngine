// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaEvent.h"
#include "UbaMemory.h"

namespace uba
{
	struct StringView;
	using Color = u32;
	constexpr inline Color ToColor(u8 r, u8 g, u8 b) { return (r << 16) + (g << 8) + b; }
	constexpr Color ColorWhite = ToColor(255, 255, 255);
	constexpr Color ColorWork = ToColor(70, 70, 100);

	class WorkTracker
	{
	public:
		virtual u32 TrackWorkStart(const StringView& desc, const Color& color) = 0;
		virtual void TrackWorkHint(u32 id, const StringView& hint) = 0;
		virtual void TrackWorkEnd(u32 id) = 0;
	};

	struct WorkContext
	{
		u32 id;
	};

	class WorkManager
	{
	public:
		using WorkFunction = Function<void(const WorkContext& context)>;
		virtual void AddWork(const WorkFunction& work, u32 count, const tchar* desc, const Color& color = ColorWork, bool highPriority = false) = 0;
		virtual u32 GetWorkerCount() = 0;
		virtual void DoWork(u32 count = 1) = 0;

		u32 TrackWorkStart(const StringView& desc, const Color& color);
		void TrackWorkHint(u32 id, const StringView& hint);
		void TrackWorkEnd(u32 id);

		void SetWorkTracker(WorkTracker* workTracker) { m_workTracker = workTracker; }
		WorkTracker* GetWorkTracker() { return m_workTracker; }

		template<typename TContainer, typename TFunc>
		void ParallelFor(u32 workCount, TContainer& container, const TFunc& func, const tchar* description = TC(""), bool highPriority = false);

	protected:
		Atomic<WorkTracker*> m_workTracker;
	};


	class WorkManagerImpl : public WorkManager
	{
	public:
		WorkManagerImpl(u32 workerCount, const tchar* workerDesc = TC("UbaWorker"));
		virtual ~WorkManagerImpl();
		virtual void AddWork(const WorkFunction& work, u32 count, const tchar* desc, const Color& color = ColorWork, bool highPriority = false) override;
		virtual u32 GetWorkerCount() override;
		virtual void DoWork(u32 count = 1) override;
		void FlushWork();

	private:
		struct Worker;
		void PushWorker(Worker* worker);
		void PushWorkerNoLock(Worker* worker);
		Worker* PopWorkerNoLock();

		Vector<Worker*> m_workers;
		struct Work { WorkFunction func; TString desc; };
		ReaderWriterLock m_workLock;
		List<Work> m_work;
		Atomic<u32> m_activeWorkerCount;
		Atomic<u32> m_workCounter;

		ReaderWriterLock m_availableWorkersLock;
		Worker* m_firstAvailableWorker = nullptr;
	};

	struct TrackWorkScope
	{
		TrackWorkScope(WorkManager& wm, const StringView& desc, const Color& color) : workManager(wm), id(wm.TrackWorkStart(desc, color)) {}
		void AddHint(const StringView& hint) { workManager.TrackWorkHint(id, hint); }
		~TrackWorkScope() { workManager.TrackWorkEnd(id); }
		WorkManager& workManager;
		u32 id;
	};



	template<typename TContainer, typename TFunc>
	void WorkManager::ParallelFor(u32 workCount, TContainer& container, const TFunc& func, const tchar* description, bool highPriority)
	{
		#if !defined( __clang_analyzer__ ) // Static analyzer claims context can leak but it can only leak when process terminates (and then it doesn't matter)

		struct Context
		{
			typename TContainer::iterator it;
			typename TContainer::iterator end;
			u32 refCount;
			u32 activeCount;
			bool isDone;
			ReaderWriterLock lock;
			Event* doneEvent;
		};

		Event doneEvent(true);

		auto context = new Context();
		context->it = container.begin();
		context->end = container.end();
		context->refCount = workCount + 1;
		context->activeCount = 0;
		context->isDone = false;
		context->doneEvent = &doneEvent;

		auto work = [context, funcCopy = func](const WorkContext&) mutable
			{
				u32 active = 0;
				while (true)
				{
					SCOPED_WRITE_LOCK(context->lock, l);
					context->activeCount -= active;
					context->isDone = context->it == context->end;
					if (context->isDone)
					{
						if (context->activeCount == 0 && context->doneEvent)
						{
							context->doneEvent->Set();
							context->doneEvent = nullptr;
						}
						if (--context->refCount)
							return;
						l.Leave();
						delete context;
						return;
					}

					auto it2 = context->it++;
					active = 1;
					context->activeCount += active;
					l.Leave();

					funcCopy(it2);
				}
			};
		
		AddWork(work, workCount, description, ColorWork, highPriority);
		work({});
		doneEvent.IsSet();

		#endif
	}
}
