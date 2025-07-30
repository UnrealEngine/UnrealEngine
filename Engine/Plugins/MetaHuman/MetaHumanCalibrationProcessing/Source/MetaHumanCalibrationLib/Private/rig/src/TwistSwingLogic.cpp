// Copyright Epic Games, Inc. All Rights Reserved.

#include "rig/TwistSwingLogic.h"

#include <rig/DriverJointControls.h>
#include <dna/Reader.h>
#include <dna/Writer.h>

#include <Eigen/Geometry>

#include <cstdint>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)


namespace
{

using dna::TwistAxis;
using dna::ArrayView;
using dna::ConstArrayView;

struct TwistSwingSetup
{
    std::vector<uint16_t> twistOutputJointIndices;
    std::vector<float> twistWeights;
    std::vector<uint16_t> swingOutputJointIndices;
    std::vector<float> swingWeights;
    dna::TwistAxis twistAxis;
};

template <class T>
inline void getSwing(Eigen::Quaternion<T>& quat, TwistAxis twistAxis)
{
    const T x = quat.x();
    const T y = quat.y();
    const T z = quat.z();
    const T w = quat.w();
    switch (twistAxis)
    {
        case TwistAxis::X:
        {
            const T new_w = -std::sqrt(x * x + w * w);
            quat.z() = (w * z + x * y) / new_w;
            quat.y() = (w * y - x * z) / new_w;
            quat.x() = 0.0f;
            quat.w() = new_w;
            break;
        }
        case TwistAxis::Y:
        {
            const T new_w = -std::sqrt(y * y + w * w);
            quat.z() = (w * z - y * x) / new_w;
            quat.y() = 0.0f;
            quat.x() = (w * x + y * z) / new_w;
            quat.w() = new_w;
            break;
        }
        case TwistAxis::Z:
        {
            const T new_w = -std::sqrt(z * z + w * w);
            quat.z() = 0.0f;
            quat.y() = (w * y + z * x) / new_w;
            quat.x() = (w * x - z * y) / new_w;
            quat.w() = new_w;
            break;
        }
    }
}

template <class T>
inline void getTwist(Eigen::Quaternion<T>& q, TwistAxis twistAxis)
{
    const auto twistIndex = static_cast<std::uint16_t>(twistAxis);
    const auto notTwistIndex0 = (twistIndex + 1u) % 3u;
    const auto notTwistIndex1 = (twistIndex + 2u) % 3u;

    q.coeffs().coeffRef(notTwistIndex0) = 0.0f;
    q.coeffs().coeffRef(notTwistIndex1) = 0.0f;

    T magnitude = std::sqrt(q.coeffs().coeff(twistIndex) * q.coeffs().coeff(twistIndex) + q.w() * q.w());
    q.coeffs() /= magnitude;

}

} // anonymous namespace


template <class T>
struct TwistSwingLogic<T>::Private
{
    std::map<int, TwistSwingSetup> setups;
    DriverJointControls driverJointControls;
    int jointCount;
    bool withJointScaling;
    
};


template <class T> 
TwistSwingLogic<T>::TwistSwingLogic() : m{new Private()}
{}
template <class T> 
TwistSwingLogic<T>::~TwistSwingLogic() = default;

template <class T> 
TwistSwingLogic<T>::TwistSwingLogic(TwistSwingLogic&&) = default;

template <class T>
TwistSwingLogic<T>& TwistSwingLogic<T>::operator=(TwistSwingLogic&&) = default;

template <class T> TwistSwingLogic<T>::TwistSwingLogic(const TwistSwingLogic& other) : m{new Private{*other.m}}
{}

template <class T>
TwistSwingLogic<T>& TwistSwingLogic<T>::operator=(const TwistSwingLogic& other){
    TwistSwingLogic<T> temp {other};
    std::swap(*this, temp);
    return *this;
}

template <class T>
void TwistSwingLogic<T>::RemoveJoints(const std::vector<int>& newToOldJointMapping)
{
    std::map<int, TwistSwingSetup> newSetups;

    const auto oldToNew = [&](int oldJointIndex) {
            for (int newIdx = 0; newIdx < static_cast<int>(newToOldJointMapping.size()); ++newIdx)
            {
                if (newToOldJointMapping[newIdx] == oldJointIndex)
                {
                    return newIdx;
                }
            }
            return -1;
        };

    for (const auto& [jointIndex, setup]  : m->setups)
    {
        const int newJointIndex = oldToNew(jointIndex);
        if (newJointIndex == -1)
        {
            continue;
        }
        TwistSwingSetup newSetup;
        newSetup.twistAxis = setup.twistAxis;

        for (std::uint16_t  i = 0u; i < setup.twistOutputJointIndices.size(); ++i)
        {
            if (oldToNew(setup.twistOutputJointIndices[i]) != -1)
            {
                newSetup.twistOutputJointIndices.push_back((std::uint16_t)oldToNew(int(setup.twistOutputJointIndices[i])));
                newSetup.twistWeights.push_back(setup.twistWeights[i]);
            }
        }
        for (std::uint16_t  i = 0u; i < setup.swingOutputJointIndices.size(); ++i)
        {
            if (oldToNew(setup.swingOutputJointIndices[i]) != -1)
            {
                newSetup.swingOutputJointIndices.push_back((std::uint16_t)oldToNew(int(setup.swingOutputJointIndices[i])));
                newSetup.swingWeights.push_back(setup.swingWeights[i]);
            }
        }

        if (!newSetup.twistOutputJointIndices.empty() || !newSetup.swingOutputJointIndices.empty())
        {
            newSetups[newJointIndex] = std::move(newSetup);
        }
    }
    m->jointCount = static_cast<int>(newToOldJointMapping.size());
    m->driverJointControls.RemoveJoints(newToOldJointMapping);
}

template <class T>
DiffData<T> TwistSwingLogic<T>::EvaluateJointsFromJoints(const DiffData<T>& jointDiff) const
{
    Vector<T> output(jointDiff.Value());

    const auto identity = Eigen::Quaternion<T>::Identity();
    for (const auto& [jointIndex, setup] : m->setups)
    {
        auto getJointQuaternion = [&](int index) -> Eigen::Quaternion<T> {
                return Eigen::AngleAxis<T>(jointDiff.Value()[index * (m->withJointScaling ? 9 : 6) + 5u], Eigen::Vector3<T>::UnitZ()) *
                       Eigen::AngleAxis<T>(jointDiff.Value()[index * (m->withJointScaling ? 9 : 6) + 4u], Eigen::Vector3<T>::UnitY()) *
                       Eigen::AngleAxis<T>(jointDiff.Value()[index * (m->withJointScaling ? 9 : 6) + 3u], Eigen::Vector3<T>::UnitX());
            };

        Eigen::Quaternion<T> q = getJointQuaternion(jointIndex);
       
        if (setup.twistOutputJointIndices.size() > 0)
        {
            Eigen::Quaternion<T> twist = q;
            getTwist<T>(twist, setup.twistAxis);
            for (std::size_t i = 0; i < setup.twistOutputJointIndices.size(); ++i)
            {
                const auto outputJointIndex = setup.twistOutputJointIndices[i];
                const Eigen::Vector3<T> euler = twist.slerp(setup.twistWeights[i], identity).toRotationMatrix().eulerAngles(0, 1, 2);
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 3u] = euler[0];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 4u] = euler[1];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 5u] = euler[2];
            }
        }

        if (setup.swingOutputJointIndices.size() > 0)
        {
            Eigen::Quaternion<T> swing = q;
            getSwing<T>(swing, setup.twistAxis);
            for (std::uint16_t  i = 0u; i < setup.swingOutputJointIndices.size(); i++)
            {
                const auto outputJointIndex = setup.swingOutputJointIndices[i];
                const Eigen::Vector3<T> euler = swing.inverse().slerp(setup.swingWeights[i], identity).toRotationMatrix().eulerAngles(0, 1, 2);
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 3u] = euler[0];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 4u] = euler[1];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 5u] = euler[2];
            }
        }
    }
    JacobianConstPtr<T> Jacobian;
    if (jointDiff.HasJacobian())
    {
        //TODO Premultiply with quaternion jacobian
        Jacobian = jointDiff.JacobianPtr();
    }
    return {std::move(output), std::move(Jacobian)};
}

template <class T>
DiffData<T> TwistSwingLogic<T>::EvaluateJointsFromRawControls(const DiffData<T>& rawControls) const
{
    Vector<T> output(m->jointCount);

    const auto identity = Eigen::Quaternion<T>::Identity();
    for (const auto& [jointIndex, setup] : m->setups)
    {
        const auto& mapping = m->driverJointControls.Mappings().at(jointIndex);
        Eigen::Quaternion<T> q = { rawControls.Value()[mapping.rawX],
                             rawControls.Value()[mapping.rawY],
                             rawControls.Value()[mapping.rawZ],
                             rawControls.Value()[mapping.rawW] };

        if (setup.swingOutputJointIndices.size() > 0)
        {
            Eigen::Quaternion<T> swing = q;
            getSwing<T>(swing, setup.twistAxis);
            for (std::uint16_t  i = 0u; i < setup.swingOutputJointIndices.size(); i++)
            {
                const auto outputJointIndex = setup.swingOutputJointIndices[i];
                const Eigen::Vector3<T> euler = identity.slerp(setup.swingWeights[i], swing).toRotationMatrix().eulerAngles(0, 1, 2);
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 3u] = euler[0];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 4u] = euler[1];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 5u] = euler[2];
            }
        }

        if (setup.twistOutputJointIndices.size() > 0)
        {
            Eigen::Quaternion<T> twist = q;
            getTwist<T>(twist, setup.twistAxis);
            for (std::uint16_t  i = 0u; i < setup.twistOutputJointIndices.size(); ++i)
            {
                const auto outputJointIndex = setup.twistOutputJointIndices[i];
                const Eigen::Vector3<T> euler = identity.slerp(setup.twistWeights[i], twist).toRotationMatrix().eulerAngles(0, 1, 2);
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 3u] = euler[0];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 4u] = euler[1];
                output[outputJointIndex * (m->withJointScaling ? 9 : 6) + 5u] = euler[2];
            }
        }
    }
    JacobianConstPtr<T> Jacobian;
    if (rawControls.HasJacobian())
    {
        //TODO Premultiply with quaternion jacobian
        Jacobian = rawControls.JacobianPtr();
    }
    return {std::move(output), std::move(Jacobian)};
}

template <class T>
bool TwistSwingLogic<T>::Init(const dna::Reader* reader, bool withJointScaling)
{
    m->withJointScaling = withJointScaling;
    const std::uint16_t swingCount = reader->getSwingCount();
    const std::uint16_t twistCount = reader->getTwistCount();
    m->jointCount = reader->getJointCount();

    m->driverJointControls.Init(reader);

    for (std::uint16_t i = 0; i < swingCount; ++i)
    {
        ConstArrayView<std::uint16_t> swingInputJointControls = reader->getSwingInputControlIndices(i);
        int ji = m->driverJointControls.JointIndexFromRawControl(swingInputJointControls[0]);
        if (ji == -1)
        {
            CARBON_CRITICAL("Missing joint control mapping for raw control {} ", swingInputJointControls[0]);
        }
        auto& setup = m->setups[ji];
        ConstArrayView<std::uint16_t> swingOutputJointIndices = reader->getSwingOutputJointIndices(i);
        setup.swingOutputJointIndices = { swingOutputJointIndices.begin(), swingOutputJointIndices.end() };
        setup.twistAxis = reader->getSwingSetupTwistAxis(i);
        ConstArrayView<float> swingBlendWeights = reader->getSwingBlendWeights(i);
        setup.swingWeights = { swingBlendWeights.begin(), swingBlendWeights.end() };
    }

    for (std::uint16_t i = 0; i < twistCount; ++i)
    {
        ConstArrayView<std::uint16_t> twistInputJointControls = reader->getTwistInputControlIndices(i);
        int ji = m->driverJointControls.JointIndexFromRawControl(twistInputJointControls[0]);
        if (ji == -1)
        {
            CARBON_CRITICAL("Missing joint control mapping for raw control {} ", twistInputJointControls[0]);
        }

        auto& setup = m->setups[ji];
        ConstArrayView<std::uint16_t> twistOutputJointIndices = reader->getTwistOutputJointIndices(i);
        setup.twistOutputJointIndices = { twistOutputJointIndices.begin(), twistOutputJointIndices.end() };
        dna::TwistAxis twistAxis = reader->getTwistSetupTwistAxis(i);
        setup.twistAxis = twistAxis;
        ConstArrayView<float> twistBlendWeights = reader->getTwistBlendWeights(i);
        setup.twistWeights = { twistBlendWeights.begin(), twistBlendWeights.end() };
    }

    return true;
}

template <class T>
void TwistSwingLogic<T>::Write(dna::Writer* writer)
{
    std::uint16_t si = 0u;
    std::uint16_t ti = 0u;
    std::vector<std::uint16_t> rawControlBuffer(4u);

    for (const auto& [jointIndex, setup] : m->setups)
    {
        const auto& mapping = m->driverJointControls.Mappings().at(jointIndex);
        rawControlBuffer[0] = mapping.rawX;
        rawControlBuffer[1] = mapping.rawY;
        rawControlBuffer[2] = mapping.rawZ;
        rawControlBuffer[3] = mapping.rawW;

        if (setup.swingOutputJointIndices.size() > 0)
        {
            writer->setSwingOutputJointIndices(si, setup.swingOutputJointIndices.data(), static_cast<std::uint16_t>(setup.swingOutputJointIndices.size()));
            writer->setSwingBlendWeights(si, setup.swingWeights.data(), static_cast<std::uint16_t>(setup.swingWeights.size()));
            writer->setSwingSetupTwistAxis(si, setup.twistAxis);
            writer->setSwingInputControlIndices(si, rawControlBuffer.data(), static_cast<uint16_t>(rawControlBuffer.size()));
            si++;
        }
        if (setup.twistOutputJointIndices.size() > 0)
        {
            writer->setTwistInputControlIndices(ti, rawControlBuffer.data(), static_cast<std::uint16_t>(rawControlBuffer.size()));
            writer->setTwistOutputJointIndices(ti, setup.twistOutputJointIndices.data(), static_cast<std::uint16_t>(setup.twistOutputJointIndices.size()));
            writer->setTwistBlendWeights(ti, setup.twistWeights.data(), static_cast<std::uint16_t>(setup.twistWeights.size()));
            writer->setTwistSetupTwistAxis(ti, setup.twistAxis);
            ti++;
        }
    }
}

template class TwistSwingLogic<float>;
template class TwistSwingLogic<double>;
 


CARBON_NAMESPACE_END(TITAN_NAMESPACE)
