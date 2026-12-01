// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/common/Pimpl.h>
#include <carbon/utils/TaskThreadPool.h>
#include <rigcalibration/HighFrequencyDatabaseDescription.h>
#include <dna/Reader.h>

#include <carbon/Common.h>
#include <vector>
#include <string>


CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class HighFrequencyDatabaseHandler
{
public:
    HighFrequencyDatabaseHandler();
    ~HighFrequencyDatabaseHandler();

    HighFrequencyDatabaseHandler(HighFrequencyDatabaseHandler&&) = delete;
    HighFrequencyDatabaseHandler(HighFrequencyDatabaseHandler&) = delete;
    HighFrequencyDatabaseHandler& operator=(HighFrequencyDatabaseHandler&&) = delete;
    HighFrequencyDatabaseHandler& operator=(const HighFrequencyDatabaseHandler&) = delete;

    void Init(const HighFrequencyDatabaseDescription& databaseDescription,
              bool withBlendshapes,
              bool preloadAll,
              const std::shared_ptr<TaskThreadPool>& taskThreadPool);

    int NumDnas() const;

    // @returns corresponding Reader pointer
    dna::Reader* GetDnaReader(int id) const;

private:
    struct Private;
    TITAN_NAMESPACE::Pimpl<Private> m;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
