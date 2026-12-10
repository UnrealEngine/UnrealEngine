# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

editable_empty_message<localizes><epic_internal>:message = ""

# Custom attribute to allow properties to be exposed in the editor
@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable<public> := class<computes>(attribute):
    # Currently, inside DigestGenerator.cpp, we elide generating ToolTip fields
    # in the digest so that we don't need to transitively put the value of the ToolTip 
    # also in the digest. It's possible in the future that we may need to extend that
    # logic to other fields here. Doing so would be trivial. Just grep for "ToolTip"
    # in DigestGenerator.cpp
    @doc("The tooltip displayed in the editor.")
    ToolTip<public>:message = editable_empty_message
    @doc("The short tooltip displayed in the editor.")
    ShortToolTip<epic_internal>:message = editable_empty_message
    @doc("The thumbnail shown in the content browser.")
    ShowThumbnail<epic_internal>:logic = false
    @doc("The categories displayed in the editor.")
    Categories<public>:[]message = array{}
    EditInline<epic_internal>:logic = true
    @doc("If true the property will only be displayed if epic developer permission exist.")
    EpicOnly<epic_internal>:logic = false
    # Deliberately has no @available gate: core libraries that set this must keep compiling for
    # projects on every Verse language version.
    @doc("If true the editor ignores the field's access specifier, including epic_internal, when deciding whether to show it. Verse code access is unchanged.")
    EditorIgnoreAccessSpecifiers<epic_internal>:logic = false

# (Temporary) custom attribute to allow non-concrete object properties to be exposed in the editor
@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_non_concrete<epic_internal> := class<computes>(attribute):
    EditInline<epic_internal>:logic = true

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_text_box<public> := class<final><computes>(editable):
    @doc("True if the editor text box should support multiple lines.")
    MultiLine<public>:logic = false
    @doc("The maximum length of the text.")
    MaxLength<public>:int = -1

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_slider<public>(t:type) := class<final><computes>(editable):
    @doc("The minimum value of the editor slider.")
    MinValue<public>:?t = false
    @doc("The maximum value of the editor slider.")
    MaxValue<public>:?t = false
    @doc("The amount the slider moves for each step.")
    SliderDelta<public>:?t = false
    @doc("Used to scale a slider exponentially. Common values are found within the range of 1-20.")
    SliderExponent<public>:?t = false
    @doc("Used to change how sensitive the field value is when moving the slider via mouse cursor.")
    MouseLinearDeltaSensitivity<public>:float = 0.0
    MouseShiftMovePixelPerDelta<public>:float = 0.0

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_number<public>(t:type) := class<final><computes>(editable):
    @doc("The minimum value the editor allows.")
    MinValue<public>:?t = false
    @doc("The maximum value the editor allows.")
    MaxValue<public>:?t = false
    @doc("Snap the spinbox to the nearest delta.")
    SpinBoxDelta<public>:?t = false

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_vector_slider<public>(t:type) := class<final><computes>(editable):
    @doc("Show the button that allows locking the vector aspect ratio.")
    ShowPreserveRatio<public>:logic = false
    @doc("Show the button that allows normalizing the vector.")
    ShowNormalize<public>:logic = false
    @doc("The minimum value allowed for each vector element.")
    MinComponentValue<public>:?t = false
    @doc("The maximum value allowed for each vector element.")
    MaxComponentValue<public>:?t = false
    @doc("The amount the slider moves for each step.")
    SliderDelta<public>:?t = false
    @doc("Used to scale a slider exponentially. Common values are found within the range of 1-20.")
    SliderExponent<public>:?t = false
    @doc("Used to change how sensitive the field value is when moving the slider via mouse cursor.")
    MouseLinearDeltaSensitivity<public>:float = 0.0
    MouseShiftMovePixelPerDelta<public>:float = 0.0

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_vector_number<public>(t:type) := class<final><computes>(editable):
    @doc("Show the button that allows locking the vector aspect ratio.")
    ShowPreserveRatio<public>:logic = false
    @doc("Show the button that allows normalizing the vector.")
    ShowNormalize<public>:logic = false
    @doc("The minimum value allowed for each vector element.")
    MinComponentValue<public>:?t = false
    @doc("The maximum value allowed for each vector element.")
    MaxComponentValue<public>:?t = false
    @doc("Snap the spinbox to the nearest delta.")
    SpinBoxDelta<public>:?t = false

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_option<epic_internal>(t:type) := class<final><computes>(editable):
    @doc("The default value used when creating this value in the editor.")
    DefaultValue<epic_internal>:?t = false

@attribscope_class @attribscope_struct @attribscope_data @customattribhandler
editable_container<public> := class<final><computes>(editable):
    @doc("If true, allows reordering of the container elements in the editor.")
    AllowReordering<public>:logic = true

# Early iteration on creating subclasses of verse classes in the content browser
@attribscope_class @customattribhandler
editor_type<epic_internal> := class<computes>(attribute):
