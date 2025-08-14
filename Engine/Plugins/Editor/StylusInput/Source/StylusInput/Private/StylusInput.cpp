// Copyright Epic Games, Inc. All Rights Reserved.

#include "StylusInput.h"

#include "StylusInputInterface.h"
#include "StylusInputUtils.h"
#include <Algo/Find.h>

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
		class FStylusInputImpl
		{
		public:
			FStylusInputImpl()
			{
#if PLATFORM_WINDOWS

	#if STYLUSINPUT_USE_WINTAB && STYLUSINPUT_USE_WINTAB_AS_DEFAULT
				AddInterface<Wintab::FWintabInterface>();
	#endif

				AddInterface<RealTimeStylus::FRealTimeStylusInterface>();

	#if STYLUSINPUT_USE_WINTAB && !STYLUSINPUT_USE_WINTAB_AS_DEFAULT
				AddInterface<Wintab::FWintabInterface>();
	#endif

#elif PLATFORM_MAC

				// TODO 

#elif PLATFORM_LINUX

				// TODO 

#endif
			}

			TArray<FName> GetAvailableInterfaces()
			{
				TArray<FName> APINames;
				APINames.Reserve(Interfaces.Num());

				for (const TUniquePtr<IStylusInputInterface>& Interface : Interfaces)
				{
					APINames.Add(Interface->GetName());
				}

				return APINames;
			}

			IStylusInputInstance* CreateInstance(SWindow& Window, const FName* InterfaceName, const bool bRequestedInterfaceOnly) const
			{
				// Helper for trying to create an instance for a given interface.
				auto CreateInstanceForInterface = [&Window](IStylusInputInterface& Interface) -> IStylusInputInstance*
				{
					if (IStylusInputInstance* Instance = Interface.CreateInstance(Window))
					{
						if (Instance->WasInitializedSuccessfully())
						{
							return Instance;
						}

						UE_LOG(LogStylusInput, Error, TEXT("Stylus input instance for interface '%s' was not initialized successfully."),
						       *Interface.GetName().ToString());

						Interface.ReleaseInstance(Instance);
					}

					return nullptr;
				};

				// Try to create an instance for the named interface.
				if (InterfaceName)
				{
					const TUniquePtr<IStylusInputInterface>* RequestedInterface = Algo::FindByPredicate(
						Interfaces, [InterfaceName](const TUniquePtr<IStylusInputInterface>& Interface) { return Interface->GetName() == *InterfaceName; });

					if (RequestedInterface)
					{
						if (IStylusInputInstance* Instance = CreateInstanceForInterface(**RequestedInterface))
						{
							return Instance;
						}
					}
					else
					{
						UE_LOG(LogStylusInput, Warning, TEXT("Requested stylus input interface '%s' is not available."), *InterfaceName->ToString());
					}
				}

				// Otherwise, try to create an instance for any available interface, unless only the requested interface is valid.
				if (!InterfaceName || !bRequestedInterfaceOnly)
				{
					for (const TUniquePtr<IStylusInputInterface>& Interface : Interfaces)
					{
						if (Interface)
						{
							if (IStylusInputInstance* Instance = CreateInstanceForInterface(*Interface))
							{
								return Instance;
							}
						}
					}
				}

				UE_LOG(LogStylusInput, Warning, TEXT("No valid stylus input interface and/or instance available."));
				return nullptr;
			}

			bool ReleaseInstance(IStylusInputInstance* Instance) const
			{
				const FName InterfaceName = Instance->GetInterfaceName();

				for (const TUniquePtr<IStylusInputInterface>& Interface : Interfaces)
				{
					if (Interface->GetName() == InterfaceName)
					{
						return Interface->ReleaseInstance(Instance);
					}
				}

				return false;
			}

		private:
			TArray<TUniquePtr<IStylusInputInterface>> Interfaces;

			template <typename InterfaceType>
			void AddInterface()
			{
				if (TUniquePtr<IStylusInputInterface> Interface = InterfaceType::Create())
				{
					Interfaces.Add(MoveTemp(Interface));
				}
			}
		};
	}

	Private::FStylusInputImpl& GetImplSingleton()
	{
		static Private::FStylusInputImpl ImplSingleton;
		return ImplSingleton;
	}

	TArray<FName> GetAvailableInterfaces()
	{
		return GetImplSingleton().GetAvailableInterfaces();
	}

	IStylusInputInstance* CreateInstance(SWindow& Window)
	{
		return GetImplSingleton().CreateInstance(Window, nullptr, false);
	}

	IStylusInputInstance* CreateInstance(SWindow& Window, const FName Interface, const bool bRequestedInterfaceOnly)
	{
		return GetImplSingleton().CreateInstance(Window, &Interface, bRequestedInterfaceOnly);
	}

	bool ReleaseInstance(IStylusInputInstance* Instance)
	{
		if (!Instance)
		{
			UE_LOG(Private::LogStylusInput, Warning, TEXT("Nullptr passed into StylusInput::ReleaseInstance()."));
			return false;
		}

		return GetImplSingleton().ReleaseInstance(Instance);
	}
}
