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
			bool manualReset;
		};

		bool Create(bool mr) { handle = CreateEvent(nullptr, mr, false, NULL); return handle != 0; }
		void Set() { SetEvent(handle); }
		void Reset() { ResetEvent(handle); }
		bool IsSet(u32 timeOutMs) { return WaitForSingleObject(handle, timeOutMs) == 0;} 
		bool GetManualReset() { return manualReset; }
		void ResetManualReset(bool mr) { manualReset = mr; }
	};

}

#endif