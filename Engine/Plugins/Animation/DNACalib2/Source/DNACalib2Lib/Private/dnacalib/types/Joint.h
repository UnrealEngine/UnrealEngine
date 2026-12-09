// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"

namespace dnac2 {

class Joint {
public:
    using allocator_type = PolyAllocator<Joint*>;

public:
    explicit Joint(tdm::rot_seq rotSeq, const tdm::rot_sign& rotSigns, const allocator_type& allocator);
    Joint(Joint* parent,
          std::uint16_t parentIndex,
          const fvec3& localTranslation,
          const rad3& localRotation,
          tdm::rot_seq rotSeq,
          const tdm::rot_sign& rotSigns,
          const allocator_type& allocator);
    Joint(const Joint& joint, const allocator_type& allocator);
    ~Joint();

    // TODO: remove, added for debugging purposes
    void setName(const char* name_);
    std::string getName() const;

    void setParent(Joint* parent, std::uint16_t parentIndex);

    const fmat4& getGlobalPose() const;
    const fmat4& getSkinningMatrix() const;
    fmat4 getLocalPose() const;

    const fvec3& getTranslation() const;
    const rad3& getRotation() const;
    const rad3& getOrient() const;
    const fvec3& getScale() const;
    const fmat4& getBindPose() const;
    rot_seq getRotationSequence() const;
    const rot_sign& getRotationSigns() const;

    void setLocalPose(const fvec3& translation_, const rad3& rotation_, const fvec3& scale_ = {1.0f, 1.0f, 1.0f});
    void setRotation(const rad3& rotation_);
    void setOrient(const rad3& orient_);
    void setTranslation(const fvec3& translation_);
    void setScale(const fvec3& scale_);

    // TODO: the client has to make sure to change the bind pose of the child joint if that joint's parent's bind pose has
    // changed. Is the bind pose going to change at all, ever?
    void setBindPose(const fvec3& neutralTranslation, const rad3& neutralRotation);
    void setBindPose(const fmat4& bindPose_);

    bool isRootJoint() const;

    friend class JointHierarchy;

private:
    void invalidate();
    void invalidateSelf();
    void invalidateChildren();
    void addChild(Joint* child);
    void removeChild(Joint* child);
    bool hasChild(Joint* child) const;

private:
    std::string name;
    Joint* parent{nullptr};
    std::uint16_t parentIndex{std::numeric_limits<std::uint16_t>::max()};
    Vector<Joint*> children;

    fvec3 translation;
    rad3 rotation;
    rad3 orient;
    fvec3 scale{1.0f, 1.0f, 1.0f};

    mutable fmat4 globalPose;
    fmat4 bindPose;
    mutable fmat4 skinningMatrix;

    mutable bool validGlobalPose{false};
    mutable bool validSkinningMatrix{false};

    tdm::rot_seq rotationSeq;
    tdm::rot_sign rotationSigns;
};

class JointHierarchy {
private:
    static void cloneJoint(const Joint& joint, std::uint16_t jointIndex, const Joint::allocator_type& allocator);

public:
    static void clone(const Vector<Joint>& neutralJoints, ArrayView<Joint> output, const Joint::allocator_type& allocator);

private:
    static ArrayView<Joint> clonedHierarchy;
};
}  // namespace dnac2
