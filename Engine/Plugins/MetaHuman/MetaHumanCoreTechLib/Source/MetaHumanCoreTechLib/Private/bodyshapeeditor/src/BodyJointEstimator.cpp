// Copyright Epic Games, Inc. All Rights Reserved.

#include "bodyshapeeditor/BodyJointEstimator.h"
#include <nls/math/Math.h>
#include <carbon/io/JsonIO.h>
#include <set>


CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct BodyJointEstimator::Private
{
    SparseMatrix<float> jjm;
    SparseMatrix<float> jvm;
    std::vector<int> surfaceJoints;
    std::vector<int> dependentJoints;
    std::vector<int> coreJoints;
};

BodyJointEstimator::BodyJointEstimator(BodyJointEstimator&& other) noexcept
    : m(std::exchange(other.m, nullptr))
{}

BodyJointEstimator& BodyJointEstimator::operator=(BodyJointEstimator&& other) noexcept
{
    if (this != &other)
    {
        m = std::exchange(other.m, nullptr);
    }
    return *this;
}

BodyJointEstimator::BodyJointEstimator(const BodyJointEstimator& other)
    : m(new Private(*other.m))
{}

BodyJointEstimator& BodyJointEstimator::operator=(const BodyJointEstimator& other)
{
    if (this != &other)
    {
        *m = *other.m;
    }
    return *this;
}

BodyJointEstimator::~BodyJointEstimator()
{
    delete m;
}

BodyJointEstimator::BodyJointEstimator() : m{new Private()}
{}

const std::vector<int>& BodyJointEstimator::SurfaceJoints() const
{
    return m->surfaceJoints;
}

const std::vector<int>& BodyJointEstimator::CoreJoints() const
{
    return m->coreJoints;
}

const std::vector<int>& BodyJointEstimator::DependentJoints() const 
{
    return m->dependentJoints;
}

const SparseMatrix<float>& BodyJointEstimator::VertexJointMatrix() const
{
    return m->jvm;
}

const SparseMatrix<float>& BodyJointEstimator::JointJointMatrix() const
{
    return m->jjm;
}

void BodyJointEstimator::Init(const std::string& json)
{
    auto jointCorrespondence = TITAN_NAMESPACE::ReadJson(json);
    Init(jointCorrespondence);
}

void BodyJointEstimator::Init(const JsonElement& json)
{
    std::vector<int> jjR = json["jjR"].Get<std::vector<int>>();
    std::vector<int> jjC = json["jjC"].Get<std::vector<int>>();
    std::vector<float> jjV = json["jjV"].Get<std::vector<float>>();
    int jointCount = json["joint_count"].Get<int>();
    int vertexCount = json["vertex_count"].Get<int>();
    m->jjm = SparseMatrix<float>(jointCount, jointCount);
    std::set<int> dependentJoints;
    
    for (int i = 0; i < jjR.size(); ++i)
    {
        m->jjm.insert(jjR[i], jjC[i]) = jjV[i];
        if(jjC[i] != jjR[i])
        {
            dependentJoints.insert(jjC[i]);
        }
    }
    m->jjm.makeCompressed();

    std::vector<int> jvR = json["jvR"].Get<std::vector<int>>();
    std::vector<int> jvC = json["jvC"].Get<std::vector<int>>();
    std::vector<float> jvV = json["jvV"].Get<std::vector<float>>();
    m->jvm = SparseMatrix<float>(vertexCount, jointCount);
    std::set<int> coreJoints;
    std::set<int> surfaceJoints;
    coreJoints.insert(0);
    for (int i = 0; i < jvR.size(); ++i)
    {
        m->jvm.insert(jvR[i], jvC[i]) = jvV[i];
        if (jvV[i] == 1.0f)
        {
            // joint is laying on vertex
            surfaceJoints.insert(jvC[i]);
        } else {
            // joint is one of core joints that define the rig
            coreJoints.insert(jvC[i]);
        }
    }
    m->coreJoints = {coreJoints.begin(), coreJoints.end()};
    m->dependentJoints = {dependentJoints.begin(), dependentJoints.end()};
    m->surfaceJoints = {surfaceJoints.begin(), surfaceJoints.end()};
    m->jvm.makeCompressed();
}

Eigen::Matrix<float, 3, -1> BodyJointEstimator::EstimateJointWorldTranslations(const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& vertices)  const 
{ 
    return vertices * m->jvm * m->jjm;
}


CARBON_NAMESPACE_END(TITAN_NAMESPACE)
