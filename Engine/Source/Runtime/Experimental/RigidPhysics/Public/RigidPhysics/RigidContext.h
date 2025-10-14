// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "RigidPhysics/RigidFwd.h"
#include "RigidPhysics/RigidLog.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	// The game callback phase.
	enum class EContextGamePhase
	{
		None,
		PreSimulate,
		PostSimulate,
		//...
	};

	// The simulation callback phase.
	enum class EContextSimPhase
	{
		None,
		PreTick,
		PostTick,
		//...
	};

	enum class ERigidMovementType
	{
		Static,
		Kinematic,
		Dynamic
	};

	class IRigidContext
	{
	public:
		IRigidContext() {}
		virtual ~IRigidContext() {}
	};



	template<EContextLockType LockTypeParam>
	class RIGIDPHYSICS_API TGameContext : public IRigidContext
	{
	public:
		static const EContextEnv ContextEnv = EContextEnv::Game;
		static const EContextLockType LockType = LockTypeParam;
		static const EContextSimPhase SimPhase = EContextSimPhase::None;
		static const bool bWriteEnabled = (LockType == EContextLockType::ReadWrite);

		TGameContext(EContextGamePhase InGamePhase)
			: GamePhase(InGamePhase)
		{
		}

		EContextGamePhase GetGamePhase() const
		{
			return GamePhase;
		}

	private:
		EContextGamePhase GamePhase;
	};

	using FGameContextRO = TGameContext<EContextLockType::ReadOnly>;
	using FGameContextRW = TGameContext<EContextLockType::ReadWrite>;


	class RIGIDPHYSICS_API FSimContextRW : public IRigidContext
	{
	public:
		static const EContextEnv ContextEnv = EContextEnv::Sim;
		static const EContextLockType LockType = EContextLockType::None;
		static const bool bWriteEnabled = true;

		FSimContextRW()
			: SimPhase(EContextSimPhase::None)
		{
		}

		EContextSimPhase GetSimPhase() const
		{
			return SimPhase;
		}

		void SetSimPhase(EContextSimPhase InSimPhase)
		{
			SimPhase = InSimPhase;
		}

	private:
		EContextSimPhase SimPhase = EContextSimPhase::None;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED