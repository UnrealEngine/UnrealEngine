// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Control.h"
#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE ControlReader {
protected:
    RDFAPI_MEMBER virtual ~ControlReader();

public:
    /**
     * Get GUI control count.
     *
     * GUI controls represent controls that animation works with and as such they are part of control board interface.
     * @return GUI control count.
     */
    virtual std::uint16_t getGUIControlCount() const = 0;
    /**
     * Get GUI control name.
     * @param guiControlIndex GUI control index.
     * @return GUI control name.
     */
    virtual StringView getGUIControlName(std::uint16_t guiControlIndex) const = 0;
    /**
     * Get GUI control minimum value.
     * @param guiControlIndex GUI control index.
     * @return GUI control from value.
     * @note 'From value' is usually 0.0 if control drives single expression or -1.0 if control is used to drive two
     * expressions.
     */
    virtual float getGUIControlFromValue(std::uint16_t guiControlIndex) const = 0;
    /**
     * Get GUI control maximum value.
     * @param guiControlIndex GUI control index.
     * @return GUI control to value.
     * @note 'To value' is usually 1.0.
     */
    virtual float getGUIControlToValue(std::uint16_t guiControlIndex) const = 0;

    /**
     * Get control count.
     * Controls are always mapped to a single expression, usually from 0.0 to 1.0, and they represent the amount of expression
     * activation. Raw, PSD, ML and RBF controls are all stored within this control list.
     * @return Control count.
     */
    virtual std::uint16_t getControlCount() const = 0;
    /**
     * Get control name.
     * @param controlIndex Control index.
     * @return Control name.
     */
    virtual StringView getControlName(std::uint16_t controlIndex) const = 0;
    /**
     * Get control type.
     * @param controlIndex Control index.
     * @return Control type.
     */
    virtual ControlType getControlType(std::uint16_t controlIndex) const = 0;
    /**
     * Get indication if control is being exported to the rig.
     *
     * This indicates if given control should be exported to the DNA file.
     * @param controlIndex Control index.
     * @return Boolean indicating if control is being exported.
     */
    virtual bool getControlExportedToRig(std::uint16_t controlIndex) const = 0;
    /**
     * Get control minimum value.
     * @param controlIndex Control index.
     * @return Control from value.
     * @note 'From value' is usually 0.0.
     */
    virtual float getControlFromValue(std::uint16_t controlIndex) const = 0;
    /**
     * Get control maximum value.
     * @param controlIndex Control index.
     * @return Control to value.
     * @note 'To value' is usually 1.0.
     */
    virtual float getControlToValue(std::uint16_t controlIndex) const = 0;

    /**
     * Get GUI to raw control mapping count.
     *
     * GUI controls are mapped to raw controls. Single GUI control can drive multiple expressions, while raw control always
     * drives exactly one expression. GUI to raw control mapping maps different expression activation ranges from GUI to raw.
     * Mapping is represented with a linear function (4 floats), defined with an X axis range (from and to value), slope and Y
     * axis cut. Y = slope * X + cut.
     * @return GUI to raw control mappings count.
     * @note Usually, GUI controls that drive single expressions would map on raw controls 1:1, with range from 0.0 to 1.0.
     * GUI controls that drive multiple (two) expressions would usually map one expression from 0.0 to -1.0, and another from
     * 0.0 to 1.0.
     */
    virtual std::uint16_t getGUIToRawCount() const = 0;
    /**
     * Get GUI (input) control index for given mapping index.
     * @param mappingIndex Mapping index.
     * @return GUI (input) control index.
     */
    virtual std::uint16_t getGUIToRawInputIndex(std::uint16_t mappingIndex) const = 0;
    /**
     * Get raw (output) control index for given mapping index.
     * @param mappingIndex Mapping index.
     * @return Raw (output) control index.
     */
    virtual std::uint16_t getGUIToRawOutputIndex(std::uint16_t mappingIndex) const = 0;
    /**
     * Get mapping function X axis range start.
     * @param mappingIndex Mapping index.
     * @return GUI (input) control from value.
     */
    virtual float getGUIToRawFromValue(std::uint16_t mappingIndex) const = 0;
    /**
     * Get mapping function X axis range end.
     * @param mappingIndex Mapping index.
     * @return GUI (input) control to value.
     */
    virtual float getGUIToRawToValue(std::uint16_t mappingIndex) const = 0;
    /**
     * Get mapping function slope.
     * @param mappingIndex Mapping index.
     * @return Linear function slope.
     */
    virtual float getGUIToRawSlopeValue(std::uint16_t mappingIndex) const = 0;
    /**
     * Get mapping function cut on Y axis.
     * @param mappingIndex Mapping index.
     * @return Linear function cut.
     */
    virtual float getGUIToRawCutValue(std::uint16_t mappingIndex) const = 0;
};

}  // namespace rdf
