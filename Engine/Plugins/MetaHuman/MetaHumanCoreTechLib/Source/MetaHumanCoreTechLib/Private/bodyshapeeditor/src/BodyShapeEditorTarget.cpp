// Copyright Epic Games, Inc. All Rights Reserved.

#include <bodyshapeeditor/BodyShapeEditorTarget.h>
#include <bodyshapeeditor/BodyShapeEditor.h>  // for ViewportConstraints2D + Constraint2D

#include <nls/geometry/Mesh.h>
#include <nrr/landmarks/LandmarkConstraints2D.h>

#include <array>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct BodyShapeEditorTarget::Impl
{
    static constexpr size_t kNumSlots = 3;
    std::array<std::shared_ptr<const Mesh<float>>, kNumSlots> meshes{};
    // -1 = no slot set. Otherwise, slot index of the first SetMesh call
    // (used as the primary-mesh fallback).
    int primarySlot = -1;

    std::vector<std::pair<int, Eigen::Vector3f>> keypoints;
    std::vector<std::pair<int, Eigen::Vector3f>> joints;
    std::vector<ViewportConstraints2D> viewports;
    std::shared_ptr<LandmarkConstraints2D<float>> landmarks2D;
    std::vector<float> jointRotations;
};

BodyShapeEditorTarget::BodyShapeEditorTarget() : m(std::make_unique<Impl>()) {}
BodyShapeEditorTarget::~BodyShapeEditorTarget() = default;

BodyShapeEditorTarget::BodyShapeEditorTarget(const BodyShapeEditorTarget& other)
    : m(std::make_unique<Impl>(*other.m)) {}

BodyShapeEditorTarget& BodyShapeEditorTarget::operator=(const BodyShapeEditorTarget& other)
{
    if (this != &other) m = std::make_unique<Impl>(*other.m);
    return *this;
}

BodyShapeEditorTarget::BodyShapeEditorTarget(BodyShapeEditorTarget&&) noexcept = default;
BodyShapeEditorTarget& BodyShapeEditorTarget::operator=(BodyShapeEditorTarget&&) noexcept = default;

BodyShapeEditorTarget& BodyShapeEditorTarget::SetMesh(MeshSlot slot, std::shared_ptr<const Mesh<float>> mesh)
{
    const auto idx = static_cast<size_t>(slot);
    if (idx >= Impl::kNumSlots) return *this;
    if (!m->meshes[idx] && mesh && m->primarySlot < 0)
        m->primarySlot = static_cast<int>(idx);
    m->meshes[idx] = std::move(mesh);
    // Recompute primary if we just cleared the primary slot.
    if (!m->meshes[idx] && m->primarySlot == static_cast<int>(idx))
    {
        m->primarySlot = -1;
        for (size_t i = 0; i < Impl::kNumSlots; ++i)
            if (m->meshes[i]) { m->primarySlot = static_cast<int>(i); break; }
    }
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::AddKeypoint(int vertex, Eigen::Vector3f pos)
{
    m->keypoints.emplace_back(vertex, std::move(pos));
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::AddJointCorrespondence(int vertex, Eigen::Vector3f pos)
{
    m->joints.emplace_back(vertex, std::move(pos));
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::SetLandmarks2D(std::shared_ptr<LandmarkConstraints2D<float>> lm)
{
    m->landmarks2D = std::move(lm);
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::AddViewportConstraints(Eigen::Matrix4f mvp, std::vector<Constraint2D> c)
{
    m->viewports.emplace_back(std::move(mvp), std::move(c));
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::AddViewportConstraints(std::vector<ViewportConstraints2D> list)
{
    for (auto& vc : list) m->viewports.push_back(std::move(vc));
    return *this;
}

BodyShapeEditorTarget& BodyShapeEditorTarget::SetJointRotations(av::ConstArrayView<float> jointRotations)
{
    m->jointRotations.assign(jointRotations.begin(), jointRotations.end());
    return *this;
}

std::shared_ptr<const Mesh<float>> BodyShapeEditorTarget::MeshFor(MeshSlot slot) const
{
    const auto idx = static_cast<size_t>(slot);
    if (idx < Impl::kNumSlots && m->meshes[idx]) return m->meshes[idx];
    return PrimaryMesh();
}

std::shared_ptr<const Mesh<float>> BodyShapeEditorTarget::PrimaryMesh() const
{
    if (m->primarySlot < 0) return nullptr;
    return m->meshes[static_cast<size_t>(m->primarySlot)];
}

bool BodyShapeEditorTarget::HasMesh(MeshSlot slot) const
{
    const auto idx = static_cast<size_t>(slot);
    return idx < Impl::kNumSlots && m->meshes[idx] != nullptr;
}

bool BodyShapeEditorTarget::HasAnyMesh() const { return m->primarySlot >= 0; }

const std::vector<std::pair<int, Eigen::Vector3f>>& BodyShapeEditorTarget::Keypoints() const { return m->keypoints; }
const std::vector<std::pair<int, Eigen::Vector3f>>& BodyShapeEditorTarget::Joints() const { return m->joints; }
const std::vector<ViewportConstraints2D>& BodyShapeEditorTarget::Viewports() const { return m->viewports; }
std::shared_ptr<LandmarkConstraints2D<float>> BodyShapeEditorTarget::Landmarks2D() const { return m->landmarks2D; }
av::ConstArrayView<float> BodyShapeEditorTarget::JointRotations() const { return {m->jointRotations.data(), m->jointRotations.size()}; }

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
