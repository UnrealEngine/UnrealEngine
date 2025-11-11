// Copyright Epic Games, Inc. All Rights Reserved.

#if PLATFORM_WINDOWS

namespace uba
{
	struct EventWin32
	{
		HANDLE handle;
		union
		{
			EventWin32* next;
			EventResetType resetType;
		};

		bool Create(EventResetType rt)
		{
			resetType = rt;
			handle = CreateEvent(nullptr, rt == EventResetType_Manual, false, NULL);
			return handle != 0;
		}

		void Set()
		{
			SetEvent(handle);
		}

		void Reset()
		{
			ResetEvent(handle);
		}

		bool IsSet(u32 timeOutMs)
		{
			return WaitForSingleObject(handle, timeOutMs) == 0;
		}

		EventResetType GetResetType()
		{
			return resetType;
		}
	};

}

#endif