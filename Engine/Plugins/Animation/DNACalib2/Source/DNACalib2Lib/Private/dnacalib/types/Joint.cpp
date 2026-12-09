// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/Joint.h"
#include "dnacalib/utils/Algorithm.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dnac2 {

Joint::Joint(tdm::rot_seq rotSeq, const tdm::rot_sign& rotSigns, const allocator_type& allocator) :
    children{allocator},
    rotationSeq{rotSeq},
    rotationSigns{rotSigns} {

    setBindPose({0.0f, 0.0f, 0.0f}, {rad{0.0f}, rad{0.0f}, rad{0.0f}});
}

Joint::Joint(Joint* parent_,
             std::uint16_t parentIndex_,
             const fvec3& localTranslation,
             const rad3& localRotation,
             tdm::rot_seq rotSeq,
             const tdm::rot_sign& rotSigns,
             const allocator_type& allocator) :
    children{allocator},
    translation{localTranslation},
    orient{localRotation},
    rotationSeq{rotSeq},
    rotationSigns{rotSigns} {

    setParent(parent_, parentIndex_);
    setBindPose(getGlobalPose());
}

Joint::Joint(const Joint& joint, const allocator_type& allocator) :
    name{joint.name},
    parent{joint.parent},
    parentIndex{joint.parentIndex},
    children{joint.children, allocator},
    translation{joint.translation},
    rotation{joint.rotation},
    orient{joint.orient},
    scale{joint.scale},
    globalPose{joint.globalPose},
    bindPose{joint.bindPose},
    skinningMatrix{joint.skinningMatrix},
    validGlobalPose{joint.validGlobalPose},
    validSkinningMatrix{joint.validSkinningMatrix},
    rotationSeq{joint.rotationSeq},
    rotationSigns{joint.rotationSigns} {
}

Joint::~Joint() {
    if (parent != nullptr) {
        parent->removeChild(this);
    }

    for (auto* child : children) {
        // TODO: currently there is a copy ctor, so you could create a joint copy, and then destroy the copy, and by doing so, set
        // the children's parent to nullptr, even though the actual parent (the original joint you made the copy from) is not
        // destroyed. This should be dealt with somehow. Should we delete copy ctor, as it doesn't really make sense?
        if (child->parent == this) {
            child->parent = nullptr;
            child->validGlobalPose = false;
        }
    }
}

void Joint::setName(const char* name_) {
    name = name_;
}

std::string Joint::getName() const {
    return name;
}

void Joint::setParent(Joint* parent_, std::uint16_t parentIndex_) {
    if (parent == parent_) {
        return;
    }
    assert((this != parent_) && !hasChild(parent_));
    if (parent != nullptr) {
        parent->removeChild(this);
    }
    parent = parent_;
    parentIndex = parentIndex_;
    if (parent != nullptr) {
        parent->addChild(this);
    }
    validGlobalPose = false;
}

const fmat4& Joint::getGlobalPose() const {
    if (!validGlobalPose) {
        if (parent == nullptr) {
            globalPose = getLocalPose();
        } else {
            globalPose = getLocalPose() * parent->getGlobalPose();
        }
        validGlobalPose = true;
    }
    return globalPose;
}

const fmat4& Joint::getSkinningMatrix() const {
    if (!validSkinningMatrix) {
        skinningMatrix = inverse(bindPose) * getGlobalPose();
        validSkinningMatrix = true;
    }
    return skinningMatrix;
}

fmat4 Joint::getLocalPose() const {
    return tdm::scale(scale) * tdm::rotate(rotation, rotationSeq, rotationSigns) *
           tdm::rotate(orient, rotationSeq, rotationSigns) * tdm::translate(translation);
}

const fvec3& Joint::getTranslation() const {
    return translation;
}

const rad3& Joint::getRotation() const {
    return rotation;
}

const rad3& Joint::getOrient() const {
    return orient;
}

const fvec3& Joint::getScale() const {
    return scale;
}

tdm::rot_seq Joint::getRotationSequence() const {
    return rotationSeq;
}

const tdm::rot_sign& Joint::getRotationSigns() const {
    return rotationSigns;
}

void Joint::setLocalPose(const fvec3& translation_, const rad3& rotation_, const fvec3& scale_) {
    translation = translation_;
    rotation = rotation_;
    scale = scale_;
    invalidate();
}

void Joint::setRotation(const rad3& rotation_) {
    rotation = rotation_;
    invalidate();
}

void Joint::setOrient(const rad3& orient_) {
    orient = orient_;
    invalidate();
    setBindPose(getGlobalPose());
}

const fmat4& Joint::getBindPose() const {
    return bindPose;
}

void Joint::setTranslation(const fvec3& translation_) {
    translation = translation_;
    invalidate();
}

void Joint::setScale(const fvec3& scale_) {
    scale = scale_;
    invalidate();
}

// TODO: the client has to make sure to change the bind pose of the child joint if that joint's parent's bind pose has
// changed. Is the bind pose going to change at all, ever?
void Joint::setBindPose(const fvec3& neutralTranslation, const rad3& neutralRotation) {
    setBindPose(getTransformationMatrix(neutralTranslation, neutralRotation, rotationSeq, rotationSigns));
}

void Joint::setBindPose(const fmat4& bindPose_) {
    bindPose = bindPose_;
    validSkinningMatrix = false;
}

bool Joint::isRootJoint() const {
    if (parent == nullptr) {
        return true;
    }
    return false;
}

void Joint::invalidate() {
    invalidateSelf();
    invalidateChildren();
}

void Joint::invalidateSelf() {
    validGlobalPose = false;
    validSkinningMatrix = false;
}

void Joint::invalidateChildren() {
    for (auto child : children) {
        child->invalidate();
    }
}

void Joint::addChild(Joint* child) {
    if (!hasChild(child)) {
        children.push_back(child);
    }
}

void Joint::removeChild(Joint* child) {
    auto iter = std::find(children.begin(), children.end(), child);
    if (iter != children.end()) {
        children.erase(iter);
    }
}

bool Joint::hasChild(Joint* child) const {
    if (std::find(children.begin(), children.end(), child) != children.end()) {
        return true;
    }
    for (auto c : children) {
        if (c->hasChild(child)) {
            return true;
        }
    }
    return false;
}

ArrayView<Joint> JointHierarchy::clonedHierarchy;

void JointHierarchy::cloneJoint(const Joint& joint, std::uint16_t jointIndex, const Joint::allocator_type& allocator) {
    const auto parentIndex = joint.parentIndex;
    if (parentIndex != std::numeric_limits<std::uint16_t>::max()) {
        clonedHierarchy[jointIndex].parent = &clonedHierarchy[parentIndex];
        clonedHierarchy[parentIndex].children.push_back(&clonedHierarchy[jointIndex]);
    } else {
        clonedHierarchy[jointIndex].parent = nullptr;
    }
    clonedHierarchy[jointIndex].parentIndex = parentIndex;
    clonedHierarchy[jointIndex].name = joint.name;
    clonedHierarchy[jointIndex].translation = joint.translation;
    clonedHierarchy[jointIndex].rotation = joint.rotation;
    clonedHierarchy[jointIndex].scale = joint.scale;
    clonedHierarchy[jointIndex].orient = joint.orient;
    clonedHierarchy[jointIndex].globalPose = joint.globalPose;
    clonedHierarchy[jointIndex].bindPose = joint.bindPose;
    clonedHierarchy[jointIndex].skinningMatrix = joint.skinningMatrix;
    clonedHierarchy[jointIndex].validGlobalPose = joint.validGlobalPose;
    clonedHierarchy[jointIndex].validSkinningMatrix = joint.validSkinningMatrix;
    clonedHierarchy[jointIndex].rotationSeq = joint.rotationSeq;
    clonedHierarchy[jointIndex].rotationSigns = joint.rotationSigns;
    clonedHierarchy[jointIndex].children = Vector<Joint*>{allocator};
}

void JointHierarchy::clone(const Vector<Joint>& neutralJoints, ArrayView<Joint> output, const Joint::allocator_type& allocator) {
    assert(output.size() > 0);
    clonedHierarchy = output;
    std::uint16_t i = 0;
    for (const auto& neutralJoint : neutralJoints) {
        cloneJoint(neutralJoint, i, allocator);
        ++i;
    }
}

}  // namespace dnac2
