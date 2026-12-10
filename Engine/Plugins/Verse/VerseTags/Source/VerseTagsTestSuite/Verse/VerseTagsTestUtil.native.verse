# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Simulation/Tags }

#############################################################
# Animal tags
#############################################################

@hide_in_editor
verse_tags_test_tag_animal<native><internal> := class<abstract>(tag){}

@hide_in_editor
verse_tags_test_tag_animal_insect<native><internal> := class<abstract>(verse_tags_test_tag_animal) {}

@hide_in_editor
verse_tags_test_tag_animal_insect_butterfly<native><internal> := class(verse_tags_test_tag_animal_insect) {}

@hide_in_editor
verse_tags_test_tag_animal_insect_wasp<native><internal> := class(verse_tags_test_tag_animal_insect) {}

@hide_in_editor
verse_tags_test_tag_animal_mammal<native><internal> := class<abstract>(verse_tags_test_tag_animal) {}

@hide_in_editor
verse_tags_test_tag_animal_mammal_human<native><internal> := class(verse_tags_test_tag_animal_mammal) {}

@hide_in_editor
verse_tags_test_tag_animal_mammal_horse<native><internal> := class(verse_tags_test_tag_animal_mammal) {}

#############################################################
# Vehcile tags
#############################################################

@hide_in_editor
verse_tags_test_tag_vehicle<native><internal> := class<abstract>(tag){}

@hide_in_editor
verse_tags_test_tag_vehicle_bike<native><internal> := class<abstract>(verse_tags_test_tag_vehicle){}

@hide_in_editor
verse_tags_test_tag_vehicle_bike_ducati<native><internal> := class(verse_tags_test_tag_vehicle_bike){}

@hide_in_editor
verse_tags_test_tag_vehicle_car<native><internal> := class<abstract>(verse_tags_test_tag_vehicle){}

@hide_in_editor
verse_tags_test_tag_vehicle_car_saab<native><internal> := class(verse_tags_test_tag_vehicle_car){}