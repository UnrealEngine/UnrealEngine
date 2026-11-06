// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/StringFwd.h"
#include "Misc/NotNull.h"
#include "Misc/OptionalFwd.h"

namespace UE::DerivedData { class FBuildWorker; }
namespace UE::DerivedData { class FBuildWorkerBuilder; }
namespace UE::DerivedData { class IBuildWorkerFactory; }

namespace UE::DerivedData
{

/**
 * A build worker registry maintains a collection of build workers.
 */
class IBuildWorkerRegistry
{
public:
	virtual ~IBuildWorkerRegistry() = default;

	/** Begins asynchronous registration of build workers by the factory. */
	virtual void BeginAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory) = 0;

	/** Ends asynchronous registration of build workers that began with BeginAsyncRegister. */
	virtual void EndAsyncRegister(TNotNull<IBuildWorkerFactory*> Factory) = 0;

	/** Registers a build worker and takes ownership of it. */
	virtual void RegisterWorker(FBuildWorker&& Worker, TNotNull<IBuildWorkerFactory*> Factory) = 0;

	/** Creates a builder to create a build worker. Load with LoadWorker. */
	virtual FBuildWorkerBuilder CreateWorker() const = 0;

	/** Loads a build worker as created through CreateWorker. */
	virtual TOptional<FBuildWorker> LoadWorker(FStringView PackagePath) const = 0;
};

} // UE::DerivedData
