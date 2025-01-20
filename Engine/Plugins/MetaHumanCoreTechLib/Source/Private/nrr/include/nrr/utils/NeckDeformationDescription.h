// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Common.h>
#include <vector>
#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class NeckDeformationDescription
{
public:
    NeckDeformationDescription() = default;
    ~NeckDeformationDescription() = default;

    bool Load(const std::string& file);

    const std::string& GetReferenceNeckDeformationDnaPath() const { return m_refNeckDeformDna; }

    const std::string& GetReferenceRdfConfigurationPath() const { return m_refRdf; }

    const std::vector<std::string>& GetJointNames() const { return m_defaultJointNames; }

private:
    std::string m_refNeckDeformDna;
    std::string m_refRdf;
    std::vector<std::string> m_defaultJointNames = { "neck_01", "neck_02", "head" };
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
