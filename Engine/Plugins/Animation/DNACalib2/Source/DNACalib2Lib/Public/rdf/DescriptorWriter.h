// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/Descriptor.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE DescriptorWriter {
protected:
    RDFAPI_MEMBER virtual ~DescriptorWriter();

public:
    /**
     * Set the unit that all distance and translation values are expressed in.
     * @param translationUnit Translation unit.
     */
    virtual void setTranslationUnit(TranslationUnit translationUnit) = 0;
    /**
     * Get the unit all angle and rotation values are expressed in.
     * @param rotationUnit Rotation unit.
     */
    virtual void setRotationUnit(RotationUnit rotationUnit) = 0;
    /**
     * Set coordinate system orientation.
     *
     * Coordinate system is represented with 3 axes, X, Y and Z.
     * Direction of each axis is defined with direction that it points towards (left, right, up, down, front, back)
     * from the point of view of default camera.
     * @param coordinateSystem Coordinate system.
     * @note
     * Unreal Engine coordinate system is defined as X front, Y right, Z up.
     * Maya coordinate system is defined as X right, Y up, Z front.
     */
    virtual void setCoordinateSystem(CoordinateSystem coordinateSystem) = 0;
    /**
     * Set the order in which rotations are applied around each axis.
     * @param rotationSequence Rotation sequence.
     */
    virtual void setRotationSequence(RotationSequence rotationSequence) = 0;
    /**
     * Set the direction (sign) of rotations around each axis.
     * @param rotationSign Rotation sign.
     */
    virtual void setRotationSign(RotationSign rotationSign) = 0;
    /**
     * Set the winding order of face vertex indices.
     * @param faceWindingOrder Face winding order.
     */
    virtual void setFaceWindingOrder(FaceWindingOrder faceWindingOrder) = 0;
    /**
     * Set predefined name for MetaHuman complexity.
     *
     * Complexity represents specific setup of raw controls and PSD network.
     * @param dbComplexity String representing MetaHuman complexity.
     */
    virtual void setDBComplexity(const char* dbComplexity) = 0;
    /**
     * Set predefined name of database that MetaHuman originates from.
     * @param dbName String representation of MetaHuman database.
     */
    virtual void setDBName(const char* dbName) = 0;
};

}  // namespace rdf
