// Copyright Epic Games, Inc. All Rights Reserved.

#include "StylusInput.h"

#include "StylusInputInterface.h"
#include "StylusInputUtils.h"

#if PLATFORM_WINDOWS
	#if STYLUSINPUT_USE_WINTAB
		#include "Windows/Wintab/WintabInterface.h"
	#endif
	#include "Windows/RealTimeStylus/RealTimeStylusInterface.h"
#endif

namespace UE::StylusInput
{
	namespace Private
	{
		class FStylusInputImpl;

		class FNotSupportedInterface final : public IStylusInputInterface
		{
		public:
			virtual ~FNotSupportedInterface() override = default;

			virtual IStylusInputInstance* CreateInstance(SWindow& Window) override { return nullptr; }

			virtual bool ReleaseInstance(IStylusInputInstance* Instance) override { return false; }

		private:
			friend FStylusInputImpl;
			static TUniquePtr<IStylusInputInterface> Create()
			{
				UE_LOG(LogStylusInput, Warning, TEXT("Stylus input is not supported for this platform."));
				return nullptr;
			}
		};

		class FStylusInputImpl
		{
		public:
			FStylusInputImpl()
				: Interface(SelectInterface())
			{
			}

			IStylusInputInstance* CreateInstance(SWindow& Window) const
			{
				if (!Interface)
				{
					UE_LOG(LogStylusInput, Error, TEXT("Platform interface not available."));
					return nullptr;
				}

				IStylusInputInstance* Instance = Interface ? Interface->CreateInstance(Window) : nullptr;

				if (Instance && !Instance->WasInitializedSuccessfully())
				{
					UE_LOG(LogStylusInput, Error, TEXT("Platform interface instance was not initialized successfully."));
					Interface->ReleaseInstance(Instance);
					Instance = nullptr;
				}

				return Instance;
			}

			bool ReleaseInstance(IStylusInputInstance* Instance) const
			{
				return Interface ? Interface->ReleaseInstance(Instance) : false;
			}

		private:
			static TUniquePtr<IStylusInputInterface> SelectInterface()
			{
#if PLATFORM_WINDOWS
	#if STYLUSINPUT_USE_WINTAB

				// Prefer using Wintab, and fall back to RealTimeStylus if not available.
				TUniquePtr<IStylusInputInterface> Interface = Wintab::FWintabInterface::Create();
				if (!Interface)
				{
					Interface = RealTimeStylus::FRealTimeStylusInterface::Create();
				}
				return Interface;

	#else

				return RealTimeStylus::FRealTimeStylusInterface::Create();

	#endif
#else

				return FNotSupportedInterface::Create();

#endif
			}

			TUniquePtr<IStylusInputInterface> Interface;
		};
	}

	Private::FStylusInputImpl& GetImplSingleton()
	{
		static Private::FStylusInputImpl ImplSingleton;
		return ImplSingleton;
	}

	IStylusInputInstance* CreateInstance(SWindow& Window)
	{
		return GetImplSingleton().CreateInstance(Window);
	}

	bool ReleaseInstance(IStylusInputInstance* Instance)
	{
		if (!Instance)
		{
			UE_LOG(Private::LogStylusInput, Warning, TEXT("Nullptr passed into FStylusInput::ReleaseInstance()."));
			return false;
		}

		return GetImplSingleton().ReleaseInstance(Instance);
	}
}
