// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "E2E/MTFOpRegistry.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Casts.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UClass;

// Helpers for libraries that call op handlers on the workers from the controller, one blocking op round trip per call.
namespace UE::MTF
{
	/** Whether an op call can change the remote state its caller caches */
	enum class EMTFOpCallType : uint8
	{
		/** Reads, or changes nothing the caller caches */
		Query,

		/** Changes remote state the caller caches: the caller's cache is dropped first */
		Change
	};

	/** An op round trip normally takes milliseconds. Longer means the controller was stuck, e.g. on a lost reply until the MTF resend 5 s later, or the op itself was slow (a sync load, garbage collection). */
	inline constexpr double OpStallSeconds = 1.0;

	/** What a caller of blocking ops counts and caches */
	class IMTFRemoteOpCallTracker
	{
	public:
		virtual ~IMTFRemoteOpCallTracker() = default;

		/** Called before a Change call: drops what the caller caches of the workers' state */
		virtual void DropCachedRemoteState() = 0;

		/** Counts one op round trip */
		virtual void CountOpCall() = 0;

		/** Counts one blocking op call, named by CallName (a literal) else OpsClass */
		virtual void NoteOpCall(const UClass* OpsClass, const TCHAR* CallName) = 0;

		/** Counts a blocking op call that took Seconds, over OpStallSeconds. Named by CallName else OpsClass. */
		virtual void AddOpStall(const UClass* OpsClass, const TCHAR* CallName, double Seconds) = 0;
	};

	/** The workers' op handlers by class, plus the tracker */
	class IMTFRemoteOpsAccess : public IMTFRemoteOpCallTracker
	{
	public:
		/** The server worker's ops of this class, null when missing */
		virtual UMTFServerOpHandler* GetServerOps(TSubclassOf<UMTFServerOpHandler> HandlerClass) = 0;

		/** A client worker's ops of this class: ClientIndex 0 is the test client, then the other clients. Null when missing. */
		virtual UMTFClientOpHandler* GetClientOps(int32 ClientIndex, TSubclassOf<UMTFClientOpHandler> HandlerClass) = 0;
	};

	/** Notes the blocking op calls in its scope with the tracker, and reports those that take over OpStallSeconds as stalls */
	class FMTFScopedOpStallCheck
	{
	public:
		FMTFScopedOpStallCheck(IMTFRemoteOpCallTracker& InTracker, const UClass* InOpsClass)
			: Tracker(InTracker)
			, OpsClass(InOpsClass)
		{
		}

		/** For a call with several ops, named by InCallName (a literal) */
		FMTFScopedOpStallCheck(IMTFRemoteOpCallTracker& InTracker, const TCHAR* InCallName)
			: Tracker(InTracker)
			, CallName(InCallName)
		{
		}

		~FMTFScopedOpStallCheck()
		{
			const double Seconds = FPlatformTime::Seconds() - StartSeconds;
			if (Seconds > OpStallSeconds)
			{
				Tracker.AddOpStall(OpsClass, CallName, Seconds);
			}
			Tracker.NoteOpCall(OpsClass, CallName);
		}

		UE_NONCOPYABLE(FMTFScopedOpStallCheck);

	private:
		IMTFRemoteOpCallTracker& Tracker;
		const UClass* OpsClass = nullptr;
		const TCHAR* CallName = nullptr;
		double StartSeconds = FPlatformTime::Seconds();
	};

	/**
	 * Calls Func (an op's UFUNCTION) on Ops, after DropCachedRemoteState when Type is Change. A default result without Ops, so
	 * not for results where the default means something, e.g. an index whose "none" is INDEX_NONE.
	 */
	template<typename OpsType, typename ResultType, typename... ParamTypes, typename... ArgTypes>
	ResultType CallRemoteOps(IMTFRemoteOpCallTracker& Tracker, EMTFOpCallType Type, OpsType* Ops, ResultType (OpsType::*Func)(ParamTypes...), ArgTypes&&... Args)
	{
		if (Type == EMTFOpCallType::Change)
		{
			Tracker.DropCachedRemoteState();
		}

		if (!Ops)
		{
			return ResultType();
		}

		Tracker.CountOpCall();
		const FMTFScopedOpStallCheck StallCheck(Tracker, Ops->GetClass());
		return (Ops->*Func)(Forward<ArgTypes>(Args)...);
	}

	/**
	 * A library's own server and client ops, resolved on first use and kept (weak). Derive, implement the two accessors and call the
	 * protected helpers.
	 */
	template<typename ServerT, typename ClientT>
	class TMTFRemoteOps
	{
	public:
		virtual ~TMTFRemoteOps() = default;

	protected:
		virtual IMTFRemoteOpsAccess& GetOpsAccess() = 0;

		/** The test client plus the other clients */
		virtual int32 GetOpsClientCount() const = 0;

		/** Null when the worker has no such ops */
		ServerT* GetServerOps();
		ClientT* GetClientOps();

		/** Client ClientIndex's ops (0: the test client's, then the others'), null when missing. Not kept, except the test client's. */
		ClientT* GetClientOpsAt(int32 ClientIndex);

		/** Calls Func (an op's UFUNCTION) on Ops, see CallRemoteOps */
		template<typename OpsType, typename ResultType, typename... ParamTypes, typename... ArgTypes>
		ResultType CallOps(EMTFOpCallType Type, OpsType* Ops, ResultType (OpsType::*Func)(ParamTypes...), ArgTypes&&... Args);

		/** CallOps on the server ops or the test client's ops, with the op of the same name on both (same result type) */
		template<typename ResultType, typename ServerOpsType, typename ClientOpsType, typename... ServerParamTypes, typename... ClientParamTypes, typename... ArgTypes>
		ResultType CallOnSide(EMTFOpCallType Type, bool bOnServer, ResultType (ServerOpsType::*ServerFunc)(ServerParamTypes...), ResultType (ClientOpsType::*ClientFunc)(ClientParamTypes...), ArgTypes&&... Args);

		/** CallOps on the server ops and the test client's ops */
		template<typename ServerOpsType, typename ClientOpsType, typename... ServerParamTypes, typename... ClientParamTypes, typename... ArgTypes>
		void CallOnBoth(EMTFOpCallType Type, void (ServerOpsType::*ServerFunc)(ServerParamTypes...), void (ClientOpsType::*ClientFunc)(ClientParamTypes...), const ArgTypes&... Args);

		/** CallOps on the test client's ops with Type, then each other client's ops as a Query */
		template<typename ClientOpsType, typename... ParamTypes, typename... ArgTypes>
		void CallOnClients(EMTFOpCallType Type, void (ClientOpsType::*Func)(ParamTypes...), const ArgTypes&... Args);

	private:
		TWeakObjectPtr<ServerT> ServerOps;
		TWeakObjectPtr<ClientT> ClientOps;
	};

	template<typename ServerT, typename ClientT>
	template<typename OpsType, typename ResultType, typename... ParamTypes, typename... ArgTypes>
	ResultType TMTFRemoteOps<ServerT, ClientT>::CallOps(EMTFOpCallType Type, OpsType* Ops, ResultType (OpsType::*Func)(ParamTypes...), ArgTypes&&... Args)
	{
		return CallRemoteOps(GetOpsAccess(), Type, Ops, Func, Forward<ArgTypes>(Args)...);
	}

	template<typename ServerT, typename ClientT>
	template<typename ResultType, typename ServerOpsType, typename ClientOpsType, typename... ServerParamTypes, typename... ClientParamTypes, typename... ArgTypes>
	ResultType TMTFRemoteOps<ServerT, ClientT>::CallOnSide(EMTFOpCallType Type, bool bOnServer, ResultType (ServerOpsType::*ServerFunc)(ServerParamTypes...), ResultType (ClientOpsType::*ClientFunc)(ClientParamTypes...), ArgTypes&&... Args)
	{
		if (bOnServer)
		{
			return CallOps(Type, GetServerOps(), ServerFunc, Forward<ArgTypes>(Args)...);
		}
		return CallOps(Type, GetClientOps(), ClientFunc, Forward<ArgTypes>(Args)...);
	}

	template<typename ServerT, typename ClientT>
	template<typename ServerOpsType, typename ClientOpsType, typename... ServerParamTypes, typename... ClientParamTypes, typename... ArgTypes>
	void TMTFRemoteOps<ServerT, ClientT>::CallOnBoth(EMTFOpCallType Type, void (ServerOpsType::*ServerFunc)(ServerParamTypes...), void (ClientOpsType::*ClientFunc)(ClientParamTypes...), const ArgTypes&... Args)
	{
		CallOps(Type, GetServerOps(), ServerFunc, Args...);
		CallOps(Type, GetClientOps(), ClientFunc, Args...);
	}

	template<typename ServerT, typename ClientT>
	template<typename ClientOpsType, typename... ParamTypes, typename... ArgTypes>
	void TMTFRemoteOps<ServerT, ClientT>::CallOnClients(EMTFOpCallType Type, void (ClientOpsType::*Func)(ParamTypes...), const ArgTypes&... Args)
	{
		CallOps(Type, GetClientOps(), Func, Args...);
		for (int32 ClientIndex = 1; ClientIndex < GetOpsClientCount(); ++ClientIndex)
		{
			CallOps(EMTFOpCallType::Query, GetClientOpsAt(ClientIndex), Func, Args...);
		}
	}

	template<typename ServerT, typename ClientT>
	ServerT* TMTFRemoteOps<ServerT, ClientT>::GetServerOps()
	{
		if (!ServerOps.IsValid())
		{
			ServerOps = Cast<ServerT>(GetOpsAccess().GetServerOps(ServerT::StaticClass()));
		}
		return ServerOps.Get();
	}

	template<typename ServerT, typename ClientT>
	ClientT* TMTFRemoteOps<ServerT, ClientT>::GetClientOps()
	{
		if (!ClientOps.IsValid())
		{
			ClientOps = Cast<ClientT>(GetOpsAccess().GetClientOps(/*ClientIndex*/ 0, ClientT::StaticClass()));
		}
		return ClientOps.Get();
	}

	template<typename ServerT, typename ClientT>
	ClientT* TMTFRemoteOps<ServerT, ClientT>::GetClientOpsAt(int32 ClientIndex)
	{
		// Client 0 is the test client's
		return ClientIndex == 0 ? GetClientOps() : Cast<ClientT>(GetOpsAccess().GetClientOps(ClientIndex, ClientT::StaticClass()));
	}

	/** Op calls of one side by name, for a once-per-test summary */
	struct FMTFOpCallCounts
	{
		TMap<FName, int32> CallsByName;
		int32 Total = 0;

		void Add(FName Name)
		{
			++CallsByName.FindOrAdd(Name);
			++Total;
		}

		/** "<Label> <Total> (<name> <count>, ...)": the TopCount most called names, most first */
		MODULARTESTFRAMEWORK_API FString Describe(const TCHAR* Label, int32 TopCount = 5) const;
	};
}
