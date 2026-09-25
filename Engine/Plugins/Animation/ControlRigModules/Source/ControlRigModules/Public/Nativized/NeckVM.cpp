// Copyright Epic Games, Inc. All Rights Reserved.
 
// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.

#include "NeckVM.h"
 
UNeckVM::UNeckVM()
{
	SetLocalizedRegistryFromStringDeferred("5876,36943,68TZ982PX466SYOA67O7PO8IW=124|D1HUJ9O7VUI1A14RQ7CVI9E0P=27,Base64:eNrlPVuMHFdW3RPHduLYTjax48SJH+NHPA/PxElwkt5sknnagz3jiXuSEAtk1XSXZwrXVPVWV9sexKLVCjYSQkLwsUK7KwR88IME+YA/PkFCCCE+9m9/AAlpWQl++EWCe+6j7vtRPeNJApZa7ql7zrnnnnte99xbtxuNRuNP0KdxDH0WbycbnywvPIo7gzKey7MyflQ2RhqjqGm63SmSXjmNIaZMcI1XEdjaTFFE2++ZCL3fGGmeb9B/T6LPep6n6L/DHA2evE95oY/EFmjajz730jxC/TWOcDD8CNqPa6ikCdoOoE83H6ynMfpylAOSZwDxooZN21jXSVa++YbcNX5k7po0sa4HDFnoelBh610POPp+iv6O3DV+ZO6aNDHcxZVoK5Zx8SMzLmmCtoOA2y6LJNtA354VsMlDgDmh49NGaP1GpVYfZ/ez/GG2tt2LkU6dNuuUCNR4WVUooRW06dEI1aZRnQUNXkJ4peJqMS8eRkU37i7HW3mxfT3KuinwN2bmzwzeOK9yaoQDFk48QVmYtPBsxpRQDwH3a0WU9e/lxRZi9pTA7FxexB/fWv/VuFNOcZjG8wKH1WOg+reM6kmdIQ4oQWKN+mgQgW94ydI1bpb0DZ4AmQ/3UTIGxcMwEhDWwE8QxbxAvZ209EYBJA0lz4DYnzNiBlWlUBIY1tm5qLMZd9GULKTxVpzBWM9LvWdlkaeofUqDlBRXbYWeJp+0K64GLyEcpYpLG2/E24ivs2a+ZDDRwcgUoIO/YR2cNqqlACxBg7wXeDu17XNmflRAcTqUNuhkbT/t5IzGkgotgTNXe+Wq7mqvXLW7WtTGYs8CtsRK+9u9qKOOi/gEI6AYCE0AeEIPUG4vGAenoUg4RD8rwbZ7aZIBf+NGuZPmKQ1e1lKlFfr7hwMOLVXhJQSgvMBB5gbFg3gmTTYyakiXLQpiRRFZsEIBC4ODlIVxXa5WPAlxlFrYx1lS3l1MyrnNKMnWcoxy93ZeRmWSZ2gMb1mNzo0pcubtBzh79ynK2RtG03TjSwS4as9kydZC1EdB2mCyomorgLpqywDQ3YGnPaqtoEg4r7mkPx+vDzbacVki1D5i+t16UyCjN6YD5kFCAUb/mjH6dvhkyEQkKpD7Lt5E9hMVc3mKQ9wZS4gTocQEWUQH2r93iNJ+VedQBJVgnUr/aV7cn4/KqL7SV5hBSs+ggbOpZ+orfYUvEThbpXpLWb8sBh2wCzQbdHHSRoYCBjBlzvccODhFlFI3OzBwdPAw5eiKJfNzoEv4J6kZgxCwblWxYjnvmnNXBzg2fcE+zWDAwE8YAxNGw7YgSpgnqsnAkPNF9FCw5wvmOdBBxZTAQg66/Z0jtNtLFonrWBIa5LYL7U6cxfNxr9xcLZK8SMrta0U+6CF2LwnsLmQbEGSt0FgNmbAsQND3N4/Svsd0GdvQJDyWGyBVQqZRrkaFO3dVIdWsQGqFnn521JkVyPASwnPSsmUxScsYHN5FgTMIDThwgeebUmHxhGhrE9IIPX3vWcHmbUsZCi7B49oHabjVg+5X42LmUdJXciqZOxO8VAMxAECvZ56zxkcjioQzITpqImQu9Lsz3QdR1om7gk19y+2x/SQabxpctxcNmP5nxvQ37T7cT0iidJwmlhR6KUPS6tEUZsyeVOrgeMksJIYaBHT799+g3V40JpM6joT0AvC6MEjjgmVjt9CyvnDqlAkeFytYt3o79Fk+T/s8rzNqwJBQTogaNZNsLZXx1t21qNiIS+uSYsoCr/plAwz0ffoFp182YUlox+XlBVnC30iyrlsLdHBVCzQI6PafXnBqgY4jIZ1WxDubZ3oie8UrZQMazpUNYtNBgaHfOkYZmnbK3IAsYR+nucdyXEaQa0GlkC2Px+zLfh1cEr0JArq9cdwueiOOhPQMDt94eUpdxAXXAlkExcZbxd3qOZD/j+NCDVGN0BxSAn1Jq9qgHDyNO3QpORFQvxEQxPBmowrd/+aL1lzCiibhTYu6ez2Ji6jobG7PdLuUySqm3hV0ecaty2FkxOVVPQ5gAB+doAP4wK7rYcQkam8Fi+NmspWUgkwWdyATmVbjvbqCkfBhPPFLdDzzQ0pHpiiRZMGE4mDIhSxaT+OuM5iY4NVgYoCBvtOXncHEhCWhQQ64iIOkWFG/YA/RMqhYxFTIQDcvnrQWMVVoCfwpLEiI2rgo8IqlKMAgcG5djZo8BHp/elLwQKpwKJgEN+HR8bvtzagXh+eXfhLG/NKLhvcIXvHnl35CEiXv8FeL/NH2zoYvkwgevoQGTH/w6nDDlwlJlFh0p6CfJP1kPUnRQtMd3XVwNbprENDt2ClndNdxJKRXZF4rO5rbjLIsThHH016ONSQxgXbAASM/PWXdyHNhSqin5DHcjLbjIkYTtbWO0ghazLniHYUBTRSpExLY+ePTlJ0p10gMuBLyOzbT4e6TiGBhq1duqxHyF8PtKIBe40OPUflpwNg+P0PHdj3MwgKoSmRflvdxtHMXk9aajRlDLMlY6QIHPz4rlmTEsxqrSabsJ+sHPgBGKsUojdDDsVHegRz4xcJe0u9FZWfzLqaDlnsFDmb72R4zfozJwM5z8+d015HvPzZ/9gR7xDanm//ZbAhbx2xLtsmI/IVO5C91Iv9aEQE+lrJu/AiTwJ8JqXEuH1D6hsbboA688QvWhrfwZ9O8c38tvz3IGvsYRNWxPPtWoV2Ly5mS8IeH9wejVReNEYvQ/nEfe8R2vJtnznE0eRjNn47yxyMWCf6RRtF6wKNif+keHnXjaSzDrJuQtQ1j4GFDPCq0VgziSqi8zcRLJUHTvOqMNn/jEHtU7Ybg8w1R2t/DLmHn9HbcH6RElfaiT7mA7dKwlcEWmfoQ7dJNEs8z0NCNZAQXMbw8zKU53uBWWMC0vteQrBFDNrXGwMG2DYMdYcQMdtO9aLObQPttW+zX1WmAsVZNJsv0iRwWGAvfHiADwDxhXma4G+a9feFQUIw1Wxer+fkFgXnJCFxVsop1pKwoM0HrKigNdWHn8UnmQugJONXPYv8jlKUYwPRxxltVT4J4Mh/fi8BIGVWTBeimZjJIp/BAlT+J0gFR5cfc0SKKYF2jxCfCJM5kfYBJBSq3XJSGaf63S4qecnfWHFOaDDOBLR3OSfHA+ULVCTsr1ZwYU7yV043+YMwf5zj0/4zZ9TRAam1BatjXfzSujHrXhdb8q3HujW0i+0EdkWGDaA86nbjfNwpiPMDRrOSl4Gua5+xj/Mze5PIaQQEGhd6YJnGaB9YNz75TLRFFKwKLUzfYsua5DZJnjt8UR40cVfwsFvkWPcY7wtKN6lgvJXZqxCrOulnpfHLvHlosZsihPmEM2j83e6Jb5SZseDnEpLFmmp0rYQYoB4p9u2BimvkYRmCY1/cmbeoL0/O7EHaW2qsza3PX7zrWTa0W/rNlPrY5Sb+35OeTOPdo4ZPmk3gpQ7/jlUsLn52f5AuVFj1IPtKMR/m08bWa44ypuiIznGSV11vicXtxqaU/J6ss8c0AbYElHoJvND4fUqS8WMvFWT3bZVFaDmyrYlTOgu+ZCL8zpAjxqwVcevDnLgvO9I6DLDN5JHsirk2PuPg63mPGoqzMJg2S+SGNFE/UsU6bIAKs9s7Qw6Pn783jYsf6bQMyHfcPHYn4YgH8u2EfwtK9VqsqUbTgVaRJKEiQb7hQQL6SBXyLvNc00vzsPE+45CqH8PaTUN+QnvIahPRYqBNIz5P63CuBgIxDeUhHpCtY3bE5vD0ZpQVAGK8FYmWIkWOvQweMv7NxMs9Sd3i6RyGjkp8Lg5EbfmWIMfC4QwfCH7DRCGGh/pAsgYWMy9AoDM7QujbECIlxsuHRv9jYuGuoOzDV8Pmo1BZhSGpTZ4jxCKev2aDER2xk0kHv+sPTjpTLYzQ2CwM1tt/wu/eVwZYncgEEdcUjzf++wLPk4ADF6oiyU782FHNCKhfAmCMZMzO15GEK1ykVnvA7rpOkRX4hdqT53YsmtgyvzoplUGPzvIeztlFcLExLsvp3I1O2oGwW1B0/OzvLHO689rgzhw/sQ+ClVMQ95XGWZbdytvBfAp+k4ipzQOqp8jNbNhDMEc2t6f9BHPGEl3PEn9k4+iiUIyUBmbVkJHYeLWkCYdafZUhc/1Dh2l5nbrUgmNNsoiont4ynFCdpEdnmKHHh19aIi7XV8P/sEt8jq4rccm4h17ft5zfVCnfAYoFUqAMASYVZEu33H69opchKBCrH370SozUcE+HZo7Uusl9/zCKjGRaVFsu+9kpQprSMyMiYsOniefR4xUNcJBEO+b5nopFdLBeM/twglt9+zFoju2eqPMrScq8E5VhlEom5lqG66L5wia4SGmx2qSOuIUi8j9XSXvvfgYBfHednCqrdOMvId2EC+Gac+d6ExzxJf/iVmCRMhc4NqS58naZEL19wB6OUNfQJ+JFtAtp7MAFGc6B7kpX02xO8TvwVkb5X28W9VUncv/8VEDem8bWSstyPVbiz7mVKtVmNVypYCrNyBZEJ45cnTWsnzgFfOxnLgxJTH3qWyHjz2l18AZb+RdhlDC65RJ6+Z7rdHe87AnNXLw+xYbGD7cRv2ayI75S3WvR/ep2VViT+u8u8/CFsqMt3Zjmqvt/1yJbvontEjLfNbY2Ua7tevD415F4R2a33AAqj90B+x+XYhk9Unatp1Yf9ZIoXW3fJRwUtkq0OafA4heIJm49NGHVD3pT00nuRw6tPVRV2LV+JH5LXyFsteggdmeTbnvfe7VTIqHB42UzSro1b2GZexxBLiGASpTLPQONW2qUkLTQgcq1XUFY6nDUXnQrKSodvyRh2aJ5h8bRLhm2Pqs9WkHyAIdB8GHZo6XVppOMVj+LcXnLPrYgWlnLDZBNFtd7+xV7KWzdKl+u2ZWfs0zjZ2FRX8tDZOtLEXrQRlfFajgWPBCTT5hNDApldePyqm8VBht/nRbL49oBEEC4+y+E1DYdfKaAQXY7KzVnEHkqHbNNioiug8T0DIrWgPe7XFN3QXhATmXndqyOGt9b2BegKeKnVqCzjItNCPVYQTDBVxnSMWxfpFs1lgjyd56pAxwQsZeVN8NY1J4Ci7c4+w7jOGh3eYpo/nEVW0NkUGZzyMKghE3Yc257OQzeXRIW5JngFmF+SUQnMeS5hMOITddlPVaYfkjXtyM8cEr1437UtqXoNv569btazii5GXsvbt9dEqb0VoHMGEsTWwodzmEGm+AW7vnUDD3SF3XbSN9w/Wp1+7URpbCdzWVQd9aoIWCOs5sg8JOt7z3W5hJ8UYQs+9G8ba4ewEqXsVU/1lgvmo9bn0rwfK7UaiB3taKuHhr4aF+14ozoPx40da06+1SuQmwB7k2PWQbLQiVEOatj6o1dLmi+ohH+/4FGy6gsZsSjfd+tomkKHuDtvDgSGdzPvkIsaa5wGuWK+Po+MG19OZ/Q4H4ZojJscueE02AEFzRGIiV+96b7Lk6nEcpIlW3RzX1aW5eiRoaVSRBQ6V4u4k1SqJiviapFsRcU2vlxLlToYdzvuoMBgg3geW1Mak0ereT8xzqzsM+rdz8lecmVPFqI+sUPrZZu7kBIewbVb8TKgGvdmMkWvLmcMu/xRy8Dg3jxVf0Ttvhqi3SYiJDYEqSo5owv7psaNVGzwm0nnfgYpj+6u5tFCNUkVtTttyxpqLEGuSUuQJ/diCVJjgedbR7wtBT8II3240A+lVSjrhYjlmvbFoDAYQJT47CA1eArbucW6IYP8WJl86WYjhukb2fshI3MRqzEiE9POUZ6zrhLag3VxFK+FLRIQ1tBrBLlBCo7KBaGDEm7kAbsg1SqBz5bbwtyEiLC8JgEGhJMoz5WqO3Q1+1m+aXqO2bU4hWeIm067t+7dgxfULCnLOrsyScv19KtTXTewinpkvJ1RnJ/JehdLkmTAW1WDpHd9GRDQh45aKw7Q60CN94nyJTr03/dcZ8qit3brZc17Np0x/RAbtG+76nDFN24OKQ6cMlwvCBZss3j77YKARdTpKN4z6Q1Kp+0c5NmZ8w5JZhxVpuaFtgrSfcRcT4oC7l6sskQyEiJkYpP2eTomDicM5SiO230auZNfU411Qs7Bsi5O5z9Nyk1W31+LNmzrbuNN3GYSxKdDfgV/7KyYH7TiuGC8FgjlR3rJfirwDqAKmVdfnD4Fy54edaCImktx19fDa+OHK0hvqfuUUs5kK4gapitg7Xmhm/8IzJ7WuA3VUNDM23EvVRIIXzVUQHPuce0jOzmGpyvxw9A3fM6Z2UZz2onKOukZxxr6cIGZM+02q5VBmtYI+Coqkac3BQvUSL+NWmbPZxHnFCuU/ESN4auofIfD6Zv843rDUzFbju4jNYay6APr8ttbLhOJ8FXKtTRfRw7AsqVF2bbMKZTRjKjBl8qKg3ln+AtUCbOHcU6DHZp1n+4pHNZpYjDE3bcsfyVpq3ctTsC+TN0/q+i+JdUY92q+lGCEbKLtPAEJjxiGkrNx8biSa2tQX8nZRYdkyF/1JeiXuMLUaw74MFntSgVcs7I7lYqWT1NwmmtXl/drqYuBGBF2+K7YkcozsO1k0+9S/n9UsnFP1LwZF706O9MaMvFhROUM4yF6Z2lYq7WuNZzqWMi6eGFX51QHwyG2YokYwAkChPMMYWdTrdnjbC4XT2tkj4D6NckexwwnbvBxkNWoC78LshFLW5iXfSdvFFx+KJOvuWQ/Np9sJGXf7uDUEyoTZrtYBF2EcyH4eLPI8nSAYcjYu/PC6IuiYuHT7AJTZ9zKRK6fawbMn0UcpK4+n/TLSDk7FSIOGVsUh2lrYta10SzL6ryyM4UvMjfmy5e921MyLmHyIDlnA9CGzMxpiM8bzjc5s7KLLskvD1JbAuoWOkLckbzVpvNKhjy0xNtfvsQvOExfEfhYqNEr8q5l7nLDmIO7a0UclfU8qYq7O05p1HwCEWdHIncToYcPaV7lVgVPRrZbpld58bqmVyHujpCnHOwt9VfQ2NPtO3GRi2y+EcqmSMAUXTl72ADzNC6wEw9j/Zz9rOytou7ShmCJMpX6IiKtdXDW7DKj+7FNdz3OFmHyNPiXDFP+meHZHbssVe9rSeLn8wFaJhicQkgSLyGLwgU+urhREK/ysKaASV+qSU0Ec6na1E5YlBJ1BJCnD6COnGnH7DyJuooqXUxEH1mSLXxw8X7Sa+ed+6ZtXfc9X4fJDhrtRV0lXrZtM+HDTMbTd1fDt5tkImS1ipceZVSUrhoXWks53x9ZyjrpoBsTOtqOCGteUF+5xavl2/GDuOgbro3D3Pr25Xj9jHRuDxdPV5DAhx1O3CQDBpw/egb/3gz9xRDwhP6TtlOhpEis1SrCkhwP8zONtlZyrtHQCjOLf/WjzwoaO/ltFBbiDb/y4v/5mD0tHwvns+uVjwXEPd/GNC0G9mQjc9S88bQMb/fVyyVFTLLsDbhu4YyylpyLsm7SRSPr2xYC5nUkx5Pe1fBHAgHR46rG5bP4zIewCdAc+5tupi0UiFL4jeWo4JhNpwkOEd/cGRR92EyT2p4TTiKY9Qe/57CN1ol5OwYngTeUFjgX1Qni4AMYZ83v6CAP3a9TPmQ43vIh5TusfOh4uWwm6w7zctlM1t2NlHnafWylb8wo3ql7gKUv5BQHgl86pcpHAAPzAt8ZGPHIXHDm4DsMc0Q5DNP35wRSTJmNN5KMiLdeTJERG7oXQTNAlEUOvzW8iIUCv4zakBjYl/gHSdqGKcgt9hj2nJhvASYoieMFYQn2etTfVKrGF+W3rOMemrPFvDDKf9r3drWG3dBPg1VhwtjFlM+Lq8gNfZ2zlGFTMNL3rHNUVIMStXesRO3/c0r0vz73Rn4=");

	LiteralMemoryStorage.InitializeFromNativeStruct(FNeckVM_LiteralMemory::StaticStruct());
	{
		FNeckVM_LiteralMemory* Literal = static_cast<FNeckVM_LiteralMemory*>(LiteralMemoryStorage.GetContainerPtr());
		Literal->Parent_Set_Transform_bInitial = false;
		Literal->Parent_Set_Transform_Space = ERigVMTransformSpace::GlobalSpace;
		Literal->Parent_Set_Transform_Weight = 1.000000f;
		Literal->Project_to_New_Parents_SetTransform_10_1_1_1_2_1_bInitial = false;
		Literal->LocalVariableDefault__SplineIK_aim_transforms.SetNum(1);
		Literal->LocalVariableDefault__SplineIK_aim_transforms[0] = FVector(0.000000,0.000000,0.000000);
		Literal->SplineIK_MathIntLess_B = 4;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_Alignment = EControlRigCurveAlignment::Stretched;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_SamplingPrecision = 12;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_RotationEaseType = ERigVMAnimEasingType::Linear;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings.bEnabled = false;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings.Scale = 1.000000f;
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings.CurveColor = FLinearColor(1.000000f,1.000000f,0.000000f,1.000000f);
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings.SegmentsColor = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Literal->SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Literal->SplineIK_FitChainToSplineCurveItemArray_Alignment = EControlRigCurveAlignment::Front;
		Literal->SplineIK_DrawControlRigSpline_1_Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Literal->SplineIK_DrawControlRigSpline_1_Detail = 16;
		Literal->SplineIK_MathIntSub_B = 1;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_Mode = ERigUnitDebugTransformMode::Axes;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_Thickness = 0.150000f;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_Scale = 10.000000f;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_Space.Type = ERigElementType::Bone;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_Space.Name = TEXT("");
		Literal->SplineIK_DebugTransformMutableItemSpace_2_DebugDrawSettings.DepthPriority = SDPG_Foreground;
		Literal->SplineIK_DebugTransformMutableItemSpace_2_DebugDrawSettings.Lifetime = -1.000000f;
		Literal->SplineIK_ParentConstraint_Parents.SetNum(1);
		Literal->SplineIK_ParentConstraint_Filter.TranslationFilter.bX = true;
		Literal->SplineIK_ParentConstraint_Filter.TranslationFilter.bY = true;
		Literal->SplineIK_ParentConstraint_Filter.TranslationFilter.bZ = true;
		Literal->SplineIK_ParentConstraint_Filter.RotationFilter.bX = true;
		Literal->SplineIK_ParentConstraint_Filter.RotationFilter.bY = true;
		Literal->SplineIK_ParentConstraint_Filter.RotationFilter.bZ = true;
		Literal->SplineIK_ParentConstraint_Filter.ScaleFilter.bX = true;
		Literal->SplineIK_ParentConstraint_Filter.ScaleFilter.bY = true;
		Literal->SplineIK_ParentConstraint_Filter.ScaleFilter.bZ = true;
		Literal->SplineIK_ParentConstraint_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
		Literal->SplineIK_ParentConstraint_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
		Literal->SplineIK_ParentConstraint_1_Filter.TranslationFilter.bX = false;
		Literal->SplineIK_ParentConstraint_1_Filter.TranslationFilter.bY = false;
		Literal->SplineIK_ParentConstraint_1_Filter.TranslationFilter.bZ = false;
		Literal->SplineIK_ParentConstraint_1_Filter.RotationFilter.bX = true;
		Literal->SplineIK_ParentConstraint_1_Filter.RotationFilter.bY = true;
		Literal->SplineIK_ParentConstraint_1_Filter.RotationFilter.bZ = true;
		Literal->SplineIK_ParentConstraint_1_Filter.ScaleFilter.bX = true;
		Literal->SplineIK_ParentConstraint_1_Filter.ScaleFilter.bY = true;
		Literal->SplineIK_ParentConstraint_1_Filter.ScaleFilter.bZ = true;
		Literal->SplineIK_AimBoneMath_Secondary.Weight = 0.000000f;
		Literal->SplineIK_AimBoneMath_Secondary.Axis = FVector(0.000000,0.000000,0.000000);
		Literal->SplineIK_AimBoneMath_Secondary.Target = FVector(0.000000,0.000000,0.000000);
		Literal->SplineIK_AimBoneMath_Secondary.Kind = EControlRigVectorKind::Location;
		Literal->SplineIK_AimBoneMath_Secondary.Space.Type = ERigElementType::Bone;
		Literal->SplineIK_AimBoneMath_Secondary.Space.Name = TEXT("");
		Literal->SplineIK_AimBoneMath_DebugSettings.bEnabled = false;
		Literal->SplineIK_AimBoneMath_DebugSettings.Scale = 10.000000f;
		Literal->SplineIK_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Literal->SplineIK_ArrayGetAtIndex_2_Index = -1;
		Literal->FWD_Neck_FindItemsWithMetadataTag_Tag = TEXT("Neck Space Null");
		Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace = ERigMetaDataNameSpace::Self;
		Literal->FWD_Neck_Get_Module_Metadata_2_2_Name = TEXT("Rig Bones");
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Name = TEXT("IK Ref Null");
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default.Type = ERigElementType::Bone;
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default.Name = TEXT("");
		Literal->FWD_Neck_SplineIK_0_Controls.SetNum(4);
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Name = TEXT("Bottom Null");
		Literal->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Index = 2;
		Literal->FWD_Neck_SplineIK_0_Primary_Axis = FVector(1.000000,0.000000,0.000000);
		Literal->FWD_Neck_SplineIK_0_Up_Axis = FVector(0.000000,-1.000000,0.000000);
		Literal->FWD_Neck_SplineIK_0_Secondary_Spline_Direction = FVector(0.000000,5.000000,0.000000);
		Literal->FWD_Neck_SplineIK_0_Spline_Mode = ESplineType::BSpline;
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Name = TEXT("Item");
		Literal->FWD_Neck_ParentConstraint_Parents.SetNum(1);
		Literal->FWD_Neck_ParentConstraint_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
		Literal->FWD_Neck_ParentConstraint_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
		Literal->FWD_Neck_Set_IKFK_Visibility_IK_Controls.SetNum(1);
		Literal->FWD_Neck_Set_IKFK_Visibility_IK_Controls[0].Type = ERigElementType::Control;
		Literal->FWD_Neck_Set_IKFK_Visibility_IK_Controls[0].Name = TEXT("head_ik_ctrl");
		Literal->FWD_Neck_ProjectTransformToNewParent_1_OldParent.Type = ERigElementType::Bone;
		Literal->FWD_Neck_ProjectTransformToNewParent_1_OldParent.Name = TEXT("root");
		Literal->FWD_Neck_Get_Module_Metadata_1_Name = TEXT("Bones");
		Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Name = TEXT("Null");
		Literal->Add_Null_Above_Replace_New = NAME_None;
		Literal->LocalVariableDefault__Control_Stack_at_Position_the_control.Type = ERigElementType::None;
		Literal->LocalVariableDefault__Control_Stack_at_Position_the_control.Name = TEXT("");
		Literal->LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
		Literal->LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
		Literal->Control_Stack_at_Position_SpawnControl_OffsetSpace = ERigVMTransformSpace::LocalSpace;
		Literal->Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
		Literal->Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
		Literal->Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
		Literal->Control_Stack_at_Position_SetMetadataTag_Tag = TEXT("Controls");
		Literal->Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Orig Parent");
		Literal->Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 3;
		Literal->Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Point;
		Literal->Orient_Bones_AimBoneMath_DebugSettings.bEnabled = false;
		Literal->Orient_Bones_AimBoneMath_DebugSettings.Scale = 10.000000f;
		Literal->Orient_Bones_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Literal->Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Literal->Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 15.000000f;
		Literal->Orient_Bones_Interpolate_T = 0.500000f;
		Literal->Create_Bone_Chain_Concat_Concat_B = TEXT("_");
		Literal->Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
		Literal->LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 1000000000.000000f;
		Literal->Set_Closest_Bone_Set_Metadata_Name = TEXT("Closest Bone");
		Literal->LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = -1.000000f;
		Literal->ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
		Literal->Axis_to_Bool_If_2_False = false;
		Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
		Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = ERigMetaDataNameSpace::Root;
		Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
		Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
		Literal->Color_Module_Controls_Get_Module_Metadata_4_1_Name = TEXT("Mirror Axis");
		Literal->CONSTR_Neck_HierarchyAddNull_Name = TEXT("neck_space");
		Literal->CONSTR_Neck_Create_Bone_Chain_Optional_Suffix = TEXT("rig");
		Literal->CONSTR_Neck_Create_Bone_Chain_Secondary_Axis = FVector(0.000000,1.000000,0.000000);
		Literal->CONSTR_Neck_Create_Bone_Chain_Kind = EControlRigVectorKind::Direction;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.bUsePreferredRotationOrder = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Limits.bDrawLimits = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Shape.bVisible = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Shape.Name = TEXT("Default");
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Proxy.bIsProxy = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Proxy.DrivenControls.Reset();
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.FilteredChannels.Reset();
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.DisplayName = TEXT("");
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.bSelectable = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Literal->CONSTR_Neck_Concat_B = TEXT("_ctrl");
		Literal->CONSTR_Neck_Control_Stack_at_Item_Null_Suffix = TEXT("_null");
		Literal->CONSTR_Neck_SetMetadataTag_2_Tag = TEXT("FK Controls");
		Literal->CONSTR_Neck_Control_Stack_at_Item_1_Name = TEXT("head");
		Literal->CONSTR_Neck_Control_Stack_at_Item_1_Null_Suffix = TEXT("_space");
		Literal->CONSTR_Neck_SpawnAnimationChannel_2_LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Literal->CONSTR_Neck_SpawnAnimationChannel_2_Name = TEXT("local");
		Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = TEXT("FK Parent");
		Literal->CONSTR_Neck_Add_Null_Below_New_Suffix = TEXT("_ik_ref");
		Literal->CONSTR_Neck_Format_Name_Concat_4_Concat_4_2_B = TEXT("_ik");
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.bUsePreferredRotationOrder = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Limits.bDrawLimits = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Shape.bVisible = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Shape.Name = TEXT("Default");
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Proxy.bIsProxy = false;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Proxy.DrivenControls.Reset();
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.FilteredChannels.Reset();
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.DisplayName = TEXT("");
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.bSelectable = true;
		Literal->CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Literal->CONSTR_Neck_SetMetadataTag_1_Tag = TEXT("IK Controls");
		Literal->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_B = TEXT("neck");
		Literal->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_2_B = TEXT("_fk_ik_switch");
		Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Neck FK IK Switch");
		Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Name = TEXT("FK IK Switch");
		Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = TEXT("FK IK Switch Parent");
		Literal->CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
		Literal->LocalVariableDefault__Find_first_in_Hierarchy_found_item.Type = ERigElementType::None;
		Literal->LocalVariableDefault__Find_first_in_Hierarchy_found_item.Name = TEXT("");
		Literal->ResolveConnector_7_1_Connector.Type = ERigElementType::Connector;
		Literal->ResolveConnector_7_1_Connector.Name = TEXT("Settings Control");
		Literal->ConstructionGraph___CONSTR_Neck_Neck_Start_Connector.Type = ERigElementType::Connector;
		Literal->ConstructionGraph___CONSTR_Neck_Neck_Start_Connector.Name = TEXT("Neck Start Bone");
		Literal->ConstructionGraph___CONSTR_Neck_Head_Connector.Type = ERigElementType::Connector;
		Literal->ConstructionGraph___CONSTR_Neck_Head_Connector.Name = TEXT("Head Bone");
		Literal->ConstructionGraph___CONSTR_Neck_Parent_Control_Connector.Type = ERigElementType::Connector;
		Literal->ConstructionGraph___CONSTR_Neck_Parent_Control_Connector.Name = TEXT("Parent Control");
		Literal->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector.Type = ERigElementType::Connector;
		Literal->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector.Name = TEXT("Neck Primary");
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Type_to_Search = ERigElementType::Bone;
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for.SetNum(1);
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for[0] = TEXT("neck");
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore.SetNum(1);
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore[0] = TEXT("ik");
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Search_for.SetNum(1);
		Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Search_for[0] = TEXT("head");
		Literal->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Module_Metadata_Name = TEXT("Parent Control");
		Literal->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = TEXT("Settings Control");

	}
	DefaultWorkMemoryStorage.InitializeFromNativeStruct(FNeckVM_WorkMemory::StaticStruct());
	{
		FNeckVM_WorkMemory* Work = static_cast<FNeckVM_WorkMemory*>(DefaultWorkMemoryStorage.GetContainerPtr());
		Work->Parent_Entry_Child.Type = ERigElementType::Bone;
		Work->Parent_Entry_Child.Name = TEXT("");
		Work->Parent_Entry_New_Parent.Type = ERigElementType::Bone;
		Work->Parent_Entry_New_Parent.Name = TEXT("");
		Work->Parent_ProjectTransformToNewParent_CachedChild.SetNum(1);
		Work->Parent_ProjectTransformToNewParent_CachedOldParent.SetNum(1);
		Work->Parent_ProjectTransformToNewParent_CachedNewParent.SetNum(1);
		Work->Parent_Set_Transform_CachedIndex.SetNum(1);
		Work->Project_to_New_Parents_ArrayIterator_3_BlockToRun = NAME_None;
		Work->Project_to_New_Parents_ArrayIterator_3_Element.Type = ERigElementType::None;
		Work->Project_to_New_Parents_ArrayIterator_3_Element.Name = TEXT("");
		Work->Project_to_New_Parents_ArrayGetAtIndex_6_Element.Type = ERigElementType::None;
		Work->Project_to_New_Parents_ArrayGetAtIndex_6_Element.Name = TEXT("");
		Work->Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedChild.SetNum(1);
		Work->Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedOldParent.SetNum(1);
		Work->Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedNewParent.SetNum(1);
		Work->Project_to_New_Parents_SetTransform_10_1_1_1_2_1_CachedIndex.SetNum(1);
		Work->Set_IKFK_Visibility_Entry_Show_Controls = false;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_BlockToRun = NAME_None;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_Element.Type = ERigElementType::None;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_Element.Name = TEXT("");
		Work->Set_IKFK_Visibility_If_1_Condition = false;
		Work->Set_IKFK_Visibility_MathBoolNot_1_Result = false;
		Work->Set_IKFK_Visibility_If_1_Result = false;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_1_BlockToRun = NAME_None;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_1_Element.Type = ERigElementType::None;
		Work->Set_IKFK_Visibility_ArrayIterator_2_1_1_Element.Name = TEXT("");
		Work->Set_IKFK_Visibility_If_Condition = false;
		Work->Set_IKFK_Visibility_If_Result = false;
		Work->SplineIK_Entry_debug = false;
		Work->SplineIK_Entry_Stretch = false;
		Work->SplineIK_Entry_Spline_Mode = ESplineType::BSpline;
		Work->SplineIK_Entry_Samples_Per_Segment = 16;
		Work->SplineIK_MathIntLess_Result = false;
		Work->SplineIK_BranchNode_4_RigVMUnitNode_BlockToRun = NAME_None;
		Work->SplineIK_ArrayIterator_3_BlockToRun = NAME_None;
		Work->SplineIK_Branch_RigVMUnitNode_BlockToRun = NAME_None;
		Work->SplineIK_FitChainToSplineCurveItemArray_1_WorkData.SetNum(1);
		Work->SplineIK_FitChainToSplineCurveItemArray_WorkData.SetNum(1);
		Work->SplineIK_BranchNode_2_RigVMUnitNode_BlockToRun = NAME_None;
		Work->SplineIK_ArrayIterator_1_BlockToRun = NAME_None;
		Work->SplineIK_ArrayIterator_1_Element.Type = ERigElementType::None;
		Work->SplineIK_ArrayIterator_1_Element.Name = TEXT("");
		Work->SplineIK_GetTransform_CachedIndex.SetNum(1);
		Work->SplineIK_ArrayIterator_2_BlockToRun = NAME_None;
		Work->SplineIK_ArrayIterator_2_Element.Type = ERigElementType::None;
		Work->SplineIK_ArrayIterator_2_Element.Name = TEXT("");
		Work->SplineIK_SetTransform_CachedIndex.SetNum(1);
		Work->SplineIK_BranchNode_3_RigVMUnitNode_BlockToRun = NAME_None;
		Work->SplineIK_Branch_1_RigVMUnitNode_BlockToRun = NAME_None;
		Work->SplineIK_ParentConstraint_Parents__IO.SetNum(1);
		Work->SplineIK_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
		Work->SplineIK_ArrayGetAtIndex_1_Element.Name = TEXT("");
		Work->SplineIK_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
		Work->SplineIK_ArrayGetAtIndex_2_Element.Name = TEXT("");
		Work->SplineIK_ParentConstraint_ChildCache.SetNum(1);
		Work->SplineIK_ParentConstraint_1_Parents__IO.SetNum(1);
		Work->SplineIK_ParentConstraint_1_ChildCache.SetNum(1);
		Work->SplineIK_GetTransform_1_CachedIndex.SetNum(1);
		Work->SplineIK_AimBoneMath_Primary__IO.Weight = 1.000000f;
		Work->SplineIK_AimBoneMath_Primary__IO.Axis = FVector(0.000000,1.000000,0.000000);
		Work->SplineIK_AimBoneMath_Primary__IO.Target = FVector(1.000000,0.000000,0.000000);
		Work->SplineIK_AimBoneMath_Primary__IO.Kind = EControlRigVectorKind::Location;
		Work->SplineIK_AimBoneMath_Primary__IO.Space.Type = ERigElementType::Bone;
		Work->SplineIK_AimBoneMath_Primary__IO.Space.Name = TEXT("");
		Work->SplineIK_AimBoneMath_PrimaryCachedSpace.SetNum(1);
		Work->SplineIK_AimBoneMath_SecondaryCachedSpace.SetNum(1);
		Work->SplineIK_AimBoneMath_bIsInitialized.SetNum(1);
		Work->SplineIK_AimBoneMath_bIsInitialized[0] = false;
		Work->FWD_Neck_Entry_IK_Control.Type = ERigElementType::Control;
		Work->FWD_Neck_Entry_IK_Control.Name = TEXT("Neck:neck_01_ctrl");
		Work->FWD_Neck_Entry_FK_or_IK = false;
		Work->FWD_Neck_Entry_Local = false;
		Work->FWD_Neck_Entry_Stretch = false;
		Work->FWD_Neck_Entry_Attach_Skeleton = false;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Name = TEXT("");
		Work->FWD_Neck_Get_Module_Metadata_2_2_Found = false;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_Parent.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_CachedParent.SetNum(1);
		Work->FWD_Neck_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_2_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_2_Element.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Value.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Found = false;
		Work->FWD_Neck_SplineIK_0_Controls__IO.SetNum(4);
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Value.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Found = false;
		Work->FWD_Neck_Get_Module_Metadata_2_Found = false;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element.Name = TEXT("");
		Work->FWD_Neck_SplineIK_0_Bones__IO.SetNum(4);
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Element.Name = TEXT("");
		Work->FWD_Neck_Get_Module_Metadata_2_1_Found = false;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Value.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Found = false;
		Work->FWD_Neck_ParentConstraint_Parents__IO.SetNum(1);
		Work->FWD_Neck_ParentConstraint_ChildCache.SetNum(1);
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_1_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_2_1_Parent.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_1_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_1_CachedParent.SetNum(1);
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Value.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Found = false;
		Work->FWD_Neck_HierarchyGetParent_2_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_2_Parent.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_CachedParent.SetNum(1);
		Work->FWD_Neck_Set_IKFK_Visibility_IK_Controls__IO.SetNum(1);
		Work->FWD_Neck_Set_IKFK_Visibility_IK_Controls__IO[0].Type = ERigElementType::Control;
		Work->FWD_Neck_Set_IKFK_Visibility_IK_Controls__IO[0].Name = TEXT("head_ik_ctrl");
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Value.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Found = false;
		Work->FWD_Neck_HierarchyGetParent_2_1_1_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_2_1_1_Parent.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_1_1_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_1_1_CachedParent.SetNum(1);
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Value.Type = ERigElementType::Bone;
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Value.Name = TEXT("");
		Work->FWD_Neck_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->FWD_Neck_ProjectTransformToNewParent_1_CachedChild.SetNum(1);
		Work->FWD_Neck_ProjectTransformToNewParent_1_CachedOldParent.SetNum(1);
		Work->FWD_Neck_ProjectTransformToNewParent_1_CachedNewParent.SetNum(1);
		Work->FWD_Neck_Set_Transform_1_CachedIndex.SetNum(1);
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_1_2_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_2_1_2_Parent.Name = TEXT("");
		Work->FWD_Neck_HierarchyGetParent_2_1_2_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_1_2_CachedParent.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_1_1_2_Parent.Type = ERigElementType::Bone;
		Work->FWD_Neck_HierarchyGetParent_2_1_1_2_Parent.Name = TEXT("");
		Work->FWD_Neck_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
		Work->FWD_Neck_ProjectTransformToNewParent_1_1_CachedChild.SetNum(1);
		Work->FWD_Neck_ProjectTransformToNewParent_1_1_CachedOldParent.SetNum(1);
		Work->FWD_Neck_ProjectTransformToNewParent_1_1_CachedNewParent.SetNum(1);
		Work->FWD_Neck_Set_Transform_1_1_CachedIndex.SetNum(1);
		Work->FWD_Neck_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
		Work->FWD_Neck_Get_Module_Metadata_Found = false;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Name = TEXT("");
		Work->FWD_Neck_Get_Module_Metadata_1_Found = false;
		Work->FWD_Neck_At_1_Element.Type = ERigElementType::None;
		Work->FWD_Neck_At_1_Element.Name = TEXT("");
		Work->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Found = false;
		Work->FWD_Neck_HierarchyGetParent_2_1_1_2_CachedChild.SetNum(1);
		Work->FWD_Neck_HierarchyGetParent_2_1_1_2_CachedParent.SetNum(1);
		Work->Add_Null_Above_Entry_Item.Type = ERigElementType::None;
		Work->Add_Null_Above_Entry_Item.Name = TEXT("");
		Work->Add_Null_Above_Return_Null.Type = ERigElementType::None;
		Work->Add_Null_Above_Return_Null.Name = TEXT("");
		Work->Add_Null_Above_Entry_New_Suffix = NAME_None;
		Work->Add_Null_Above_Entry_Replace_Suffix = NAME_None;
		Work->Add_Null_Above_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
		Work->Add_Null_Above_HierarchyGetParent_Parent.Name = TEXT("");
		Work->Add_Null_Above_HierarchyGetParent_CachedChild.SetNum(1);
		Work->Add_Null_Above_HierarchyGetParent_CachedParent.SetNum(1);
		Work->Add_Null_Above_Replace_Name = NAME_None;
		Work->Add_Null_Above_Replace_Result = NAME_None;
		Work->Add_Null_Above_Concat_Result = NAME_None;
		Work->Add_Null_Above_GetTransform_1_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_Entry_Parent.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Entry_Parent.Name = TEXT("");
		Work->Control_Stack_at_Position_Entry_Name = NAME_None;
		Work->Control_Stack_at_Position_Entry_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->Control_Stack_at_Position_Entry_Settings.bUsePreferredRotationOrder = false;
		Work->Control_Stack_at_Position_Entry_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitPitch.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitPitch.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitYaw.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitYaw.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitRoll.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitRoll.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->Control_Stack_at_Position_Entry_Settings.Limits.bDrawLimits = true;
		Work->Control_Stack_at_Position_Entry_Settings.Shape.bVisible = true;
		Work->Control_Stack_at_Position_Entry_Settings.Shape.Name = TEXT("Default");
		Work->Control_Stack_at_Position_Entry_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->Control_Stack_at_Position_Entry_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Work->Control_Stack_at_Position_Entry_Settings.Proxy.bIsProxy = false;
		Work->Control_Stack_at_Position_Entry_Settings.Proxy.DrivenControls.Reset();
		Work->Control_Stack_at_Position_Entry_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->Control_Stack_at_Position_Entry_Settings.FilteredChannels.Reset();
		Work->Control_Stack_at_Position_Entry_Settings.DisplayName = TEXT("");
		Work->Control_Stack_at_Position_Entry_Settings.bSelectable = true;
		Work->Control_Stack_at_Position_Entry_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->Control_Stack_at_Position_Entry_Add_Null = false;
		Work->Control_Stack_at_Position_Entry_Add_Bottom_Null = false;
		Work->Control_Stack_at_Position_Entry_Add_Secondary_Control = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.bUsePreferredRotationOrder = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Limits.bDrawLimits = true;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Shape.bVisible = true;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Shape.Name = TEXT("Default");
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Proxy.bIsProxy = false;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Proxy.DrivenControls.Reset();
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.FilteredChannels.Reset();
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.DisplayName = TEXT("");
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.bSelectable = true;
		Work->Control_Stack_at_Position_Entry_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->Control_Stack_at_Position_Return_Control.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Return_Control.Name = TEXT("");
		Work->Control_Stack_at_Position_Return_Null.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Return_Null.Name = TEXT("");
		Work->Control_Stack_at_Position_Return_Secondary.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Return_Secondary.Name = TEXT("");
		Work->Control_Stack_at_Position_Return_Bottom_Null.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Return_Bottom_Null.Name = TEXT("");
		Work->Control_Stack_at_Position_Entry_Control_Suffix = TEXT("_ctrl");
		Work->Control_Stack_at_Position_Entry_Null_Suffix = TEXT("_null");
		Work->Control_Stack_at_Position_Entry_Zero_Controls = false;
		Work->Control_Stack_at_Position_Entry_Orient_to_World = false;
		Work->Control_Stack_at_Position_Entry_Tag_Controls = false;
		Work->Control_Stack_at_Position_Concat_Result = NAME_None;
		Work->Control_Stack_at_Position_SpawnControl_Item.Type = ERigElementType::Bone;
		Work->Control_Stack_at_Position_SpawnControl_Item.Name = TEXT("");
		Work->Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_GetTransform_1_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_Set_Transform_1_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_GetTransform_2_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_Set_Transform_1_1_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_BranchNode_2_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_Concat_2_Result = NAME_None;
		Work->Control_Stack_at_Position_Concat_2_1_Result = NAME_None;
		Work->Control_Stack_at_Position_SpawnControl_1_Item.Type = ERigElementType::Bone;
		Work->Control_Stack_at_Position_SpawnControl_1_Item.Name = TEXT("");
		Work->Control_Stack_at_Position_Branch_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_Add_Null_Above_Null.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_Add_Null_Above_Null.Name = TEXT("");
		Work->Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Success = false;
		Work->Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_GetTransform_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_Set_Transform_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Position_BranchNode_1_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_If_1_Condition = false;
		Work->Control_Stack_at_Position_If_1_Result.Type = ERigElementType::None;
		Work->Control_Stack_at_Position_If_1_Result.Name = TEXT("");
		Work->Control_Stack_at_Position_Concat_1_1_Result = NAME_None;
		Work->Control_Stack_at_Position_HierarchyAddNull_1_Item.Type = ERigElementType::Bone;
		Work->Control_Stack_at_Position_HierarchyAddNull_1_Item.Name = TEXT("");
		Work->Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Success = false;
		Work->Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Success = false;
		Work->Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
		Work->Control_Stack_at_Position_SetMetadataTag_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Item_Entry_Item.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Entry_Item.Name = TEXT("");
		Work->Control_Stack_at_Item_Entry_Parent.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Entry_Parent.Name = TEXT("");
		Work->Control_Stack_at_Item_Entry_Name = NAME_None;
		Work->Control_Stack_at_Item_Entry_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->Control_Stack_at_Item_Entry_Settings.bUsePreferredRotationOrder = false;
		Work->Control_Stack_at_Item_Entry_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitPitch.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitPitch.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitYaw.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitYaw.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitRoll.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitRoll.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->Control_Stack_at_Item_Entry_Settings.Limits.bDrawLimits = true;
		Work->Control_Stack_at_Item_Entry_Settings.Shape.bVisible = true;
		Work->Control_Stack_at_Item_Entry_Settings.Shape.Name = TEXT("Default");
		Work->Control_Stack_at_Item_Entry_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->Control_Stack_at_Item_Entry_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Work->Control_Stack_at_Item_Entry_Settings.Proxy.bIsProxy = false;
		Work->Control_Stack_at_Item_Entry_Settings.Proxy.DrivenControls.Reset();
		Work->Control_Stack_at_Item_Entry_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->Control_Stack_at_Item_Entry_Settings.FilteredChannels.Reset();
		Work->Control_Stack_at_Item_Entry_Settings.DisplayName = TEXT("");
		Work->Control_Stack_at_Item_Entry_Settings.bSelectable = true;
		Work->Control_Stack_at_Item_Entry_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->Control_Stack_at_Item_Entry_Add_Null = false;
		Work->Control_Stack_at_Item_Entry_Add_Bottom_Null = false;
		Work->Control_Stack_at_Item_Entry_Add_Secondary_Control = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.bUsePreferredRotationOrder = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Limits.bDrawLimits = true;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Shape.bVisible = true;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Shape.Name = TEXT("Default");
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Proxy.bIsProxy = false;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Proxy.DrivenControls.Reset();
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.FilteredChannels.Reset();
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.DisplayName = TEXT("");
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.bSelectable = true;
		Work->Control_Stack_at_Item_Entry_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->Control_Stack_at_Item_Return_Control.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Return_Control.Name = TEXT("");
		Work->Control_Stack_at_Item_Return_Null.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Return_Null.Name = TEXT("");
		Work->Control_Stack_at_Item_Return_Secondary.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Return_Secondary.Name = TEXT("");
		Work->Control_Stack_at_Item_Return_Bottom_Null.Type = ERigElementType::None;
		Work->Control_Stack_at_Item_Return_Bottom_Null.Name = TEXT("");
		Work->Control_Stack_at_Item_Entry_Control_Suffix = TEXT("_ctrl");
		Work->Control_Stack_at_Item_Entry_Null_Suffix = TEXT("_null");
		Work->Control_Stack_at_Item_Entry_Zero_Controls = false;
		Work->Control_Stack_at_Item_Entry_Orient_to_World = false;
		Work->Control_Stack_at_Item_Entry_Tag_Controls = false;
		Work->Control_Stack_at_Item_GetTransform_1_CachedIndex.SetNum(1);
		Work->Control_Stack_at_Item_DISPATCH_RigDispatch_CoreNotEquals_Result = false;
		Work->Control_Stack_at_Item_If_Condition = false;
		Work->Control_Stack_at_Item_If_False = NAME_None;
		Work->Control_Stack_at_Item_If_Result = NAME_None;
		Work->Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Success = false;
		Work->Add_Null_Below_Entry_Item.Type = ERigElementType::None;
		Work->Add_Null_Below_Entry_Item.Name = TEXT("");
		Work->Add_Null_Below_Entry_New_Suffix = NAME_None;
		Work->Add_Null_Below_Entry_Replace_Suffix = NAME_None;
		Work->Add_Null_Below_Return_Null.Type = ERigElementType::Bone;
		Work->Add_Null_Below_Return_Null.Name = TEXT("");
		Work->Add_Null_Below_Entry_Use_Transform = false;
		Work->Add_Null_Below_Replace_Name = NAME_None;
		Work->Add_Null_Below_Replace_Result = NAME_None;
		Work->Add_Null_Below_Concat_Result = NAME_None;
		Work->Add_Null_Below_DISPATCH_RigVMDispatch_If_Condition = false;
		Work->Add_Null_Below_GetTransform_1_CachedIndex.SetNum(1);
		Work->Orient_Bones_Entry_Primary_Axis = FVector(1.000000,0.000000,0.000000);
		Work->Orient_Bones_Entry_Secondary_Axis = FVector(0.000000,0.000000,1.000000);
		Work->Orient_Bones_Entry_Kind = EControlRigVectorKind::Direction;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
		Work->Orient_Bones_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
		Work->Orient_Bones_HierarchyGetParent_Parent.Name = TEXT("");
		Work->Orient_Bones_HierarchyGetParent_CachedChild.SetNum(1);
		Work->Orient_Bones_HierarchyGetParent_CachedParent.SetNum(1);
		Work->Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Success = false;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Name = TEXT("");
		Work->Orient_Bones_HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
		Work->Orient_Bones_HierarchyGetParent_1_Parent.Name = TEXT("");
		Work->Orient_Bones_HierarchyGetParent_1_CachedChild.SetNum(1);
		Work->Orient_Bones_HierarchyGetParent_1_CachedParent.SetNum(1);
		Work->Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_Result = false;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_If_Condition = false;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Name = TEXT("");
		Work->Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_Result = false;
		Work->Orient_Bones_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->Orient_Bones_GetTransform_4_1_1_CachedIndex.SetNum(1);
		Work->Orient_Bones_AimBoneMath_Primary__IO.Weight = 1.000000f;
		Work->Orient_Bones_AimBoneMath_Primary__IO.Axis = FVector(1.000000,0.000000,0.000000);
		Work->Orient_Bones_AimBoneMath_Primary__IO.Target = FVector(1.000000,0.000000,0.000000);
		Work->Orient_Bones_AimBoneMath_Primary__IO.Kind = EControlRigVectorKind::Location;
		Work->Orient_Bones_AimBoneMath_Primary__IO.Space.Type = ERigElementType::Bone;
		Work->Orient_Bones_AimBoneMath_Primary__IO.Space.Name = TEXT("");
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Name = TEXT("");
		Work->Orient_Bones_GetTransform_4_1_1_1_CachedIndex.SetNum(1);
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Weight = 1.000000f;
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Axis = FVector(0.000000,0.000000,1.000000);
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Target = FVector(1.000000,0.000000,0.000000);
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Kind = EControlRigVectorKind::Direction;
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Space.Type = ERigElementType::Bone;
		Work->Orient_Bones_AimBoneMath_Secondary__IO.Space.Name = TEXT("");
		Work->Orient_Bones_AimBoneMath_PrimaryCachedSpace.SetNum(1);
		Work->Orient_Bones_AimBoneMath_SecondaryCachedSpace.SetNum(1);
		Work->Orient_Bones_AimBoneMath_bIsInitialized.SetNum(1);
		Work->Orient_Bones_AimBoneMath_bIsInitialized[0] = false;
		Work->Orient_Bones_Set_Transform_1_CachedIndex.SetNum(1);
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element.Name = TEXT("");
		Work->Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Value.Type = ERigElementType::Bone;
		Work->Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Value.Name = TEXT("");
		Work->Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Found = false;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
		Work->Orient_Bones_Set_Transform_CachedIndex.SetNum(1);
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Name = TEXT("");
		Work->Orient_Bones_GetTransform_CachedIndex.SetNum(1);
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element.Type = ERigElementType::None;
		Work->Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element.Name = TEXT("");
		Work->Orient_Bones_GetTransform_1_CachedIndex.SetNum(1);
		Work->Create_Bone_Chain_Entry_Name = TEXT("NewBone");
		Work->Create_Bone_Chain_Entry_Optional_Suffix = NAME_None;
		Work->Create_Bone_Chain_Entry_Parent.Type = ERigElementType::Bone;
		Work->Create_Bone_Chain_Entry_Parent.Name = TEXT("");
		Work->Create_Bone_Chain_Entry_Debug_Thickness = 2.000000f;
		Work->Create_Bone_Chain_Entry_Debug_Scale = 15.000000f;
		Work->Create_Bone_Chain_Entry_Kind = EControlRigVectorKind::Direction;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		Work->Create_Bone_Chain_Concat_Concat_3_Result = NAME_None;
		Work->Create_Bone_Chain_EndsWith_Result = false;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Condition = false;
		Work->Create_Bone_Chain_Concat_1_Concat_Result = NAME_None;
		Work->Create_Bone_Chain_DISPATCH_RigDispatch_FromString_Result = NAME_None;
		Work->Create_Bone_Chain_Concat_1_Concat_1_Result = NAME_None;
		Work->Create_Bone_Chain_Concat_1_Concat_2_Result = NAME_None;
		Work->Create_Bone_Chain_Concat_1_Concat_3_Result = NAME_None;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Result = NAME_None;
		Work->Create_Bone_Chain_HierarchyAddBone_Item.Type = ERigElementType::Bone;
		Work->Create_Bone_Chain_HierarchyAddBone_Item.Name = TEXT("");
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Type = ERigElementType::None;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Name = TEXT("");
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_Result = false;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Condition = false;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element.Type = ERigElementType::None;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element.Name = TEXT("");
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Result.Type = ERigElementType::None;
		Work->Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Result.Name = TEXT("");
		Work->Create_Bone_Chain_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->Create_Bone_Chain_Concat_Concat_Result = NAME_None;
		Work->Create_Bone_Chain_Concat_Concat_1_Result = NAME_None;
		Work->Create_Bone_Chain_Concat_Concat_2_Result = NAME_None;
		Work->FindClosestBone_Entry_Item.Type = ERigElementType::None;
		Work->FindClosestBone_Entry_Item.Name = TEXT("");
		Work->FindClosestBone_Return_Value.Type = ERigElementType::None;
		Work->FindClosestBone_Return_Value.Name = TEXT("");
		Work->LocalVariable__FindClosestBone_closestDistanceSoFar = 1000000000.000000f;
		Work->FindClosestBone_ArrayIterator_BlockToRun = NAME_None;
		Work->FindClosestBone_ArrayIterator_Element.Type = ERigElementType::None;
		Work->FindClosestBone_ArrayIterator_Element.Name = TEXT("");
		Work->FindClosestBone_Branch_BlockToRun = NAME_None;
		Work->FindClosestBone_GetTransform_CachedIndex.SetNum(1);
		Work->FindClosestBone_GetTransform_1_CachedIndex.SetNum(1);
		Work->Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
		Work->Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Type = ERigElementType::None;
		Work->Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Name = TEXT("");
		Work->Set_Closest_Bone_FindClosestBone_Value.Type = ERigElementType::None;
		Work->Set_Closest_Bone_FindClosestBone_Value.Name = TEXT("");
		Work->Set_Closest_Bone_Set_Metadata_Success = false;
		Work->Scale_Module_Controls_Entry_Global_Scale = 1.000000;
		Work->Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		Work->Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
		Work->Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
		Work->Scale_Module_Controls_SetShapeTransform_Control = TEXT("clavicle_l_ctrl");
		Work->Scale_Module_Controls_GetShapeTransform_CachedControlIndex.SetNum(1);
		Work->Scale_Module_Controls_Multiply_1_Multiply_1_A = FVector(1.000000,1.000000,1.000000);
		Work->Scale_Module_Controls_Multiply_1_Multiply_1_B = FVector(1.000000,1.000000,1.000000);
		Work->Scale_Module_Controls_SetShapeTransform_CachedControlIndex.SetNum(1);
		Work->ColorizeControls_Entry_Y_Plane = false;
		Work->ColorizeControls_Entry_Z_Plane = false;
		Work->ColorizeControls_Entry_Negative = false;
		Work->LocalVariable__ColorizeControls_position = 1.000000f;
		Work->LocalVariable__ColorizeControls_isNegative = -1.000000f;
		Work->ColorizeControls_Branch_2_BlockToRun = NAME_None;
		Work->ColorizeControls_ArrayIterator_BlockToRun = NAME_None;
		Work->ColorizeControls_ArrayIterator_Element.Type = ERigElementType::None;
		Work->ColorizeControls_ArrayIterator_Element.Name = TEXT("");
		Work->ColorizeControls_BranchNode_BlockToRun = NAME_None;
		Work->ColorizeControls_GetTransform_2_Item__IO.Type = ERigElementType::Control;
		Work->ColorizeControls_GetTransform_2_Item__IO.Name = TEXT("");
		Work->ColorizeControls_GetTransform_2_CachedIndex.SetNum(1);
		Work->ColorizeControls_BranchNode_1_BlockToRun = NAME_None;
		Work->ColorizeControls_GetTransform_2_1_Item__IO.Type = ERigElementType::Control;
		Work->ColorizeControls_GetTransform_2_1_Item__IO.Name = TEXT("");
		Work->ColorizeControls_GetTransform_2_1_CachedIndex.SetNum(1);
		Work->ColorizeControls_BranchNode_2_BlockToRun = NAME_None;
		Work->ColorizeControls_GetTransform_2_1_1_Item__IO.Type = ERigElementType::Control;
		Work->ColorizeControls_GetTransform_2_1_1_Item__IO.Name = TEXT("");
		Work->ColorizeControls_GetTransform_2_1_1_CachedIndex.SetNum(1);
		Work->ColorizeControls_MathFloatGreater_Result = false;
		Work->ColorizeControls_Branch_BlockToRun = NAME_None;
		Work->ColorizeControls_SetControlColor_1_Control = NAME_None;
		Work->ColorizeControls_SetControlColor_1_CachedControlIndex.SetNum(1);
		Work->ColorizeControls_MathFloatLess_Result = false;
		Work->ColorizeControls_Branch_1_BlockToRun = NAME_None;
		Work->ColorizeControls_SetControlColor_1_1_CachedControlIndex.SetNum(1);
		Work->ColorizeControls_MathBoolOr_Result = false;
		Work->ColorizeControls_Branch_1_1_BlockToRun = NAME_None;
		Work->ColorizeControls_SetControlColor_1_1_1_CachedControlIndex.SetNum(1);
		Work->Axis_to_Bool_Return_X = false;
		Work->Axis_to_Bool_Return_Y = false;
		Work->Axis_to_Bool_Return_Z = false;
		Work->Axis_to_Bool_Return_Is_Negative = false;
		Work->Axis_to_Bool_Greater_Result = false;
		Work->Axis_to_Bool_Less_Result = false;
		Work->Axis_to_Bool_Greater_1_Result = false;
		Work->Axis_to_Bool_Less_1_Result = false;
		Work->Axis_to_Bool_Greater_2_Result = false;
		Work->Axis_to_Bool_Less_2_Result = false;
		Work->Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result = false;
		Work->Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result = false;
		Work->Color_Module_Controls_Entry_Override = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolNot_Result = false;
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_Condition = false;
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Value = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Found = false;
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_Result = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Condition = false;
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Value = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Found = false;
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Result = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Condition = false;
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Value = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Found = false;
		Work->Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Result = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
		Work->Color_Module_Controls_Get_Module_Metadata_4_1_Found = false;
		Work->Color_Module_Controls_Greater_Result = false;
		Work->Color_Module_Controls_Less_Result = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolOr_Result = false;
		Work->Color_Module_Controls_Greater_1_Result = false;
		Work->Color_Module_Controls_Less_1_Result = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolOr_1_Result = false;
		Work->Color_Module_Controls_Greater_2_Result = false;
		Work->Color_Module_Controls_Less_2_Result = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolOr_2_Result = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result = false;
		Work->Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result = false;
		Work->Color_Module_Controls_If_2_Result = false;
		Work->CONSTR_Neck_Entry_Neck_Start_Connector.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_Entry_Neck_Start_Connector.Name = TEXT("Neck Start Bone");
		Work->CONSTR_Neck_Entry_Head_Connector.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_Entry_Head_Connector.Name = TEXT("Head Bone");
		Work->CONSTR_Neck_Entry_Parent_Control_Connector.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_Entry_Parent_Control_Connector.Name = TEXT("Parent Control");
		Work->CONSTR_Neck_Entry_Settings_Control_Connector.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_Entry_Settings_Control_Connector.Name = TEXT("");
		Work->CONSTR_Neck_Entry_prefix = NAME_None;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.bUsePreferredRotationOrder = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitPitch.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitPitch.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitYaw.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitYaw.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitRoll.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitRoll.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Limits.bDrawLimits = true;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Shape.bVisible = true;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Shape.Name = TEXT("Square_Thick");
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Proxy.bIsProxy = false;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Proxy.DrivenControls.Reset();
		Work->CONSTR_Neck_Entry_Head_IK_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.FilteredChannels.Reset();
		Work->CONSTR_Neck_Entry_Head_IK_Settings.DisplayName = TEXT("");
		Work->CONSTR_Neck_Entry_Head_IK_Settings.bSelectable = true;
		Work->CONSTR_Neck_Entry_Head_IK_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.bUsePreferredRotationOrder = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitPitch.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitPitch.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitYaw.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitYaw.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitRoll.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitRoll.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Limits.bDrawLimits = true;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Shape.bVisible = true;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Shape.Name = TEXT("Circle_Thick");
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Shape.Transform = FTransform(FQuat(-1.000000,-0.000000,0.000000,0.000000), FVector(0.000000,0.000000,0.000000), FVector(2.000000,2.000000,10.000000));
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Proxy.bIsProxy = false;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Proxy.DrivenControls.Reset();
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.FilteredChannels.Reset();
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.DisplayName = TEXT("");
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.bSelectable = true;
		Work->CONSTR_Neck_Entry_Neck_FK_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.bUsePreferredRotationOrder = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitTranslationZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitPitch.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitPitch.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitYaw.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitYaw.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitRoll.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitRoll.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleX.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleX.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleY.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleY.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleZ.bMinimum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.LimitScaleZ.bMaximum = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Limits.bDrawLimits = true;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Shape.bVisible = true;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Shape.Name = TEXT("Arrow4_Thick");
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Shape.Transform = FTransform(FQuat(0.000000,-0.000000,0.000000,1.000000), FVector(0.000000,0.000000,15.000000), FVector(3.000000,3.000000,10.000000));
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Proxy.bIsProxy = false;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Proxy.DrivenControls.Reset();
		Work->CONSTR_Neck_Entry_Head_FK_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.FilteredChannels.Reset();
		Work->CONSTR_Neck_Entry_Head_FK_Settings.DisplayName = TEXT("");
		Work->CONSTR_Neck_Entry_Head_FK_Settings.bSelectable = true;
		Work->CONSTR_Neck_Entry_Head_FK_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
		Work->CONSTR_Neck_Entry_FK_IK_Default = false;
		Work->LocalVariable__CONSTR_Neck_neck_space.Type = ERigElementType::Bone;
		Work->LocalVariable__CONSTR_Neck_neck_space.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_bIsConnected = false;
		Work->CONSTR_Neck_ResolveConnector_1_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_1_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_1_bIsConnected = false;
		Work->CONSTR_Neck_HierarchyGetChainItemArray_CachedStart.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetChainItemArray_CachedEnd.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetChainItemArray_CachedChain.SetNum(1);
		Work->CONSTR_Neck_Set_Module_Metadata_Success = false;
		Work->CONSTR_Neck_GetTransform_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_HierarchyAddNull_Item.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_HierarchyAddNull_Item.Name = TEXT("");
		Work->CONSTR_Neck_SetMetadataTag_3_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_Get_Module_Metadata_2_Found = false;
		Work->CONSTR_Neck_At_2_Element.Type = ERigElementType::None;
		Work->CONSTR_Neck_At_2_Element.Name = TEXT("");
		Work->CONSTR_Neck_Create_Bone_Chain_Name = TEXT("NewBone");
		Work->CONSTR_Neck_HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_HierarchyGetParent_1_Parent.Name = TEXT("");
		Work->CONSTR_Neck_HierarchyGetParent_1_CachedChild.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetParent_1_CachedParent.SetNum(1);
		Work->CONSTR_Neck_Set_Module_Metadata_1_Success = false;
		Work->CONSTR_Neck_Get_Module_Metadata_Found = false;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_CoreEquals_4_Result = false;
		Work->CONSTR_Neck_RigVMFunction_MathBoolNot_Result = false;
		Work->CONSTR_Neck_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
		Work->CONSTR_Neck_At_Element.Type = ERigElementType::None;
		Work->CONSTR_Neck_At_Element.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_Name = NAME_None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_Result.Type = ERigElementType::None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_Result.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_Result = false;
		Work->CONSTR_Neck_Control_Stack_at_Item_Control.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_Control.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_Null.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_Secondary.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_Secondary.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_Bottom_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_Bottom_Null.Name = TEXT("");
		Work->CONSTR_Neck_SetMetadataTag_2_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Control.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Control.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Null.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Secondary.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Secondary.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Bottom_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_1_Bottom_Null.Name = TEXT("");
		Work->CONSTR_Neck_SetMetadataTag_2_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_SpawnAnimationChannel_2_Item.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_SpawnAnimationChannel_2_Item.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_3_Success = false;
		Work->CONSTR_Neck_SetShapeTransform_1_Control = NAME_None;
		Work->CONSTR_Neck_GetShapeTransform_1_CachedControlIndex.SetNum(1);
		Work->CONSTR_Neck_ResolveConnector_2_1_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_2_1_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_2_1_bIsConnected = false;
		Work->CONSTR_Neck_GetTransform_2_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_GetTransform_3_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_SetShapeTransform_1_CachedControlIndex.SetNum(1);
		Work->CONSTR_Neck_At_1_Element.Type = ERigElementType::None;
		Work->CONSTR_Neck_At_1_Element.Name = TEXT("");
		Work->CONSTR_Neck_Add_Null_Above_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Add_Null_Above_Null.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
		Work->CONSTR_Neck_HierarchyGetParent_2_Parent.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_HierarchyGetParent_2_Parent.Name = TEXT("");
		Work->CONSTR_Neck_HierarchyGetParent_2_CachedChild.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetParent_2_CachedParent.SetNum(1);
		Work->CONSTR_Neck_Add_Null_Below_Null.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_Add_Null_Below_Null.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_Success = false;
		Work->CONSTR_Neck_HierarchyGetParent_3_Parent.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_HierarchyGetParent_3_Parent.Name = TEXT("");
		Work->CONSTR_Neck_HierarchyGetParent_3_CachedChild.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetParent_3_CachedParent.SetNum(1);
		Work->CONSTR_Neck_Format_Name_Concat_4_Concat_4_Result = NAME_None;
		Work->CONSTR_Neck_Format_Name_Concat_4_Concat_4_1_Result = NAME_None;
		Work->CONSTR_Neck_Format_Name_Concat_4_Concat_4_2_Result = NAME_None;
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Control.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Control.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Null.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Secondary.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Secondary.Name = TEXT("");
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Bottom_Null.Type = ERigElementType::None;
		Work->CONSTR_Neck_Control_Stack_at_Item_2_Bottom_Null.Name = TEXT("");
		Work->CONSTR_Neck_SetMetadataTag_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_SetShapeTransform_Control = NAME_None;
		Work->CONSTR_Neck_GetShapeTransform_CachedControlIndex.SetNum(1);
		Work->CONSTR_Neck_ResolveConnector_2_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_2_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_2_bIsConnected = false;
		Work->CONSTR_Neck_GetTransform_2_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_GetTransform_3_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_SetShapeTransform_CachedControlIndex.SetNum(1);
		Work->CONSTR_Neck_ResolveConnector_1_1_1_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_1_1_1_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_1_1_1_bIsConnected = false;
		Work->CONSTR_Neck_GetTransform_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_Set_Transform_1_CachedIndex.SetNum(1);
		Work->CONSTR_Neck_SpawnAnimationChannel_Item.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_SpawnAnimationChannel_Item.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_1_1_2_Result.Type = ERigElementType::Connector;
		Work->CONSTR_Neck_ResolveConnector_1_1_2_Result.Name = TEXT("");
		Work->CONSTR_Neck_ResolveConnector_1_1_2_bIsConnected = false;
		Work->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_Result = NAME_None;
		Work->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_1_Result = NAME_None;
		Work->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_2_Result = NAME_None;
		Work->CONSTR_Neck_SpawnAnimationChannel_1_Item.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_SpawnAnimationChannel_1_Item.Name = TEXT("");
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Value = NAME_None;
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Success = false;
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Success = false;
		Work->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Success = false;
		Work->CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = false;
		Work->CONSTR_Neck_Finalize_Controls_Scale_Module_Controls_Global_Scale = 1.000000;
		Work->CONSTR_Neck_Finalize_Controls_Color_Module_Controls_Override = false;
		Work->CONSTR_Neck_Get_Module_Metadata_3_1_Found = false;
		Work->CONSTR_Neck_Get_Module_Metadata_1_1_Found = false;
		Work->CONSTR_Neck_Get_Module_Metadata_1_1_1_Found = false;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_CoreEquals_3_Result = false;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_Condition = false;
		Work->CONSTR_Neck_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
		Work->CONSTR_Neck_HierarchyGetParent_Parent.Name = TEXT("");
		Work->CONSTR_Neck_HierarchyGetParent_CachedChild.SetNum(1);
		Work->CONSTR_Neck_HierarchyGetParent_CachedParent.SetNum(1);
		Work->CONSTR_Neck_Concat_A = NAME_None;
		Work->CONSTR_Neck_Concat_Result = NAME_None;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_False__IO.Type = ERigElementType::Control;
		Work->CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_False__IO.Name = TEXT("");
		Work->CONSTR_Neck_Get_Module_Metadata_1_Found = false;
		Work->Connect_to_Module_Metadata_Entry_Connector.Type = ERigElementType::Connector;
		Work->Connect_to_Module_Metadata_Entry_Connector.Name = TEXT("Parent Control");
		Work->Connect_to_Module_Metadata_Entry_Module_Metadata_Name = TEXT("FK Null");
		Work->Connect_to_Module_Metadata_Entry_Module_Metadata_NameSpace = ERigMetaDataNameSpace::Root;
		Work->Connect_to_Module_Metadata_Return_Found = false;
		Work->Connect_to_Module_Metadata_GetCandidates_1_Connector.Type = ERigElementType::None;
		Work->Connect_to_Module_Metadata_GetCandidates_1_Connector.Name = TEXT("");
		Work->Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_2_Result = false;
		Work->Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
		Work->Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_BlockToRun = NAME_None;
		Work->Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Element.Type = ERigElementType::None;
		Work->Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Element.Name = TEXT("");
		Work->Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Found = false;
		Work->Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Value.Type = ERigElementType::Bone;
		Work->Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Value.Name = TEXT("");
		Work->Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_Result = false;
		Work->Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_Entry_Item.Type = ERigElementType::Bone;
		Work->Find_first_in_Hierarchy_Entry_Item.Name = TEXT("");
		Work->Find_first_in_Hierarchy_Entry_Type_to_Search = ERigElementType::All;
		Work->Find_first_in_Hierarchy_Entry_Children = false;
		Work->Find_first_in_Hierarchy_Return_Item_Found.Type = ERigElementType::None;
		Work->Find_first_in_Hierarchy_Return_Item_Found.Name = TEXT("");
		Work->LocalVariable__Find_first_in_Hierarchy_found = false;
		Work->LocalVariable__Find_first_in_Hierarchy_bad_name = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Type = ERigElementType::None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Name = TEXT("");
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_Element = NAME_None;
		Work->Find_first_in_Hierarchy_Contains_2_Name = NAME_None;
		Work->Find_first_in_Hierarchy_Contains_2_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_Element = NAME_None;
		Work->Find_first_in_Hierarchy_Contains_1_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_1_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_1_RigVMFunction_MathBoolAnd_1_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_1_1_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_1_RigVMFunction_MathBoolAnd_1_1_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_HierarchyGetParentsItemArray_CachedChild.SetNum(1);
		Work->Find_first_in_Hierarchy_HierarchyGetParentsItemArray_CachedParents.SetNum(1);
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
		Work->Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_Element = NAME_None;
		Work->Find_first_in_Hierarchy_Contains_Name = NAME_None;
		Work->Find_first_in_Hierarchy_Contains_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_Result = false;
		Work->Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->Get_Module_Metadata_1_Found = false;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Name = TEXT("");
		Work->GetAnimationChannel_Value = false;
		Work->ResolveConnector_7_1_Result.Type = ERigElementType::Connector;
		Work->ResolveConnector_7_1_Result.Name = TEXT("");
		Work->ResolveConnector_7_1_bIsConnected = false;
		Work->GetAnimationChannel_Control = NAME_None;
		Work->DISPATCH_RigDispatch_GetMetadata_2_Value = NAME_None;
		Work->DISPATCH_RigDispatch_GetMetadata_2_Found = false;
		Work->GetAnimationChannel_CachedChannelKey.SetNum(1);
		Work->GetAnimationChannel_CachedChannelHash.SetNum(1);
		Work->GetAnimationChannel_CachedChannelHash[0] = -1;
		Work->RigVMFunction_MathBoolOr_Result = false;
		Work->GetAnimationChannel_1_Value = false;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
		Work->GetAnimationChannel_1_Control = NAME_None;
		Work->GetAnimationChannel_1_CachedChannelKey.SetNum(1);
		Work->GetAnimationChannel_1_CachedChannelHash.SetNum(1);
		Work->GetAnimationChannel_1_CachedChannelHash[0] = -1;
		Work->GetAnimationChannel_2_Value = false;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
		Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Name = TEXT("");
		Work->GetAnimationChannel_2_Control = NAME_None;
		Work->GetAnimationChannel_2_CachedChannelKey.SetNum(1);
		Work->GetAnimationChannel_2_CachedChannelHash.SetNum(1);
		Work->GetAnimationChannel_2_CachedChannelHash[0] = -1;
		Work->ConstructionGraph___CONSTR_Neck_prefix = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Found = false;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_Result = false;
		Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Connector.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Connector.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Result.Type = ERigElementType::Connector;
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Result.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_bIsConnected = false;
		Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedChild.SetNum(1);
		Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedParents.SetNum(1);
		Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Item_Found.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Item_Found.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_Result = false;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Found = false;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_1_Result = false;
		Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Connector.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Connector.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_Result.Type = ERigElementType::Connector;
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_Result.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_bIsConnected = false;
		Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedChild.SetNum(1);
		Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedParents.SetNum(1);
		Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Item_Found.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Item_Found.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_1_Result = false;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element.Name = TEXT("");
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;
		Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Found = false;
		Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Value.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Value.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Control = NAME_None;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Value.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Value.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Channel = NAME_None;
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelKey.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelHash.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelHash[0] = -1;
		Work->RigVMModel_Backwards_Solve_Graph___At_Element.Type = ERigElementType::None;
		Work->RigVMModel_Backwards_Solve_Graph___At_Element.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_Control = NAME_None;
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelKey.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelHash.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelHash[0] = -1;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Value.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Value.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_Parent.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_Parent.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedChild.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedParent.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedChild.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedParent.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Found = false;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_Parent.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___At_1_Element.Type = ERigElementType::None;
		Work->RigVMModel_Backwards_Solve_Graph___At_1_Element.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedChild.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedParent.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedChild.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedParent.SetNum(1);
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value.Type = ERigElementType::Bone;
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value.Name = TEXT("");
		Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Found = false;

	}
	(void)FVariableInfo::Module_Settings_Name.Resolve();
	(void)FVariableInfo::Module_Settings_Type.Resolve();
	(void)FVariableInfo::Head_IK_Settings_Name.Resolve();
	(void)FVariableInfo::Head_IK_Settings_Type.Resolve();
	(void)FVariableInfo::Head_FK_Settings_Name.Resolve();
	(void)FVariableInfo::Head_FK_Settings_Type.Resolve();
	(void)FVariableInfo::Neck_FK_Settings_Name.Resolve();
	(void)FVariableInfo::Neck_FK_Settings_Type.Resolve();
	(void)FVariableInfo::FK_IK_Default_Name.Resolve();
	(void)FVariableInfo::FK_IK_Default_Type.Resolve();
	(void)FVariableInfo::Local_Spline_Out_Name.Resolve();
	(void)FVariableInfo::Local_Spline_Out_Type.Resolve();
	(void)FVariableInfo::Template_Spline_Out_Name.Resolve();
	(void)FVariableInfo::Template_Spline_Out_Type.Resolve();
	(void)FEntryName::Forwards_Solve.Resolve();
	(void)FEntryName::Construction.Resolve();
	(void)FEntryName::Connector.Resolve();
	(void)FEntryName::Backwards_Solve.Resolve();
	(void)FBlockName::ExecuteContext.Resolve();
	(void)FBlockName::Completed.Resolve();
	(void)FBlockName::True.Resolve();
	(void)FBlockName::False.Resolve();
	(void)FBlockName::RunInstructions.Resolve();

	RegisterClassForHash(2131546466, StaticClass());
}
 
UNeckVM::~UNeckVM()
{
	Reset_Internal();
}

void FNeckVM_LiteralMemory::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_DebugSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_DebugSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_WorldOffset);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Set_Transform_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__SplineIK_local_spline);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Secondary_Spline_Direction);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Primary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Create_Bone_Chain_Secondary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_SecondaryAxis);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Up_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_Rotations);
	URigVMNativized::CollectObjectReference(OutDependencies, ResolveConnector_7_1_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__SplineIK_template_transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_Neck_Start_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__Find_first_in_Hierarchy_found_item);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Search_for);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__SplineIK_offset_positions);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_Parent_Control_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_Head_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__SplineIK_aim_transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_Space);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_SetControlVisibility_2_Pattern);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__Control_Stack_at_Position_the_null);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariableDefault__Control_Stack_at_Position_the_control);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_OldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_IKFK_Visibility_IK_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DrawControlRigSpline_1_Color);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ParentConstraint_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_2_Default);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_FindItemsWithMetadataTag_Tag);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_2_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_1_1_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_2_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Module_Metadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_Concat_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_1_Concat_3_B);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Replace_New);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_Set_Metadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_2_B);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_2_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_SetMetadataTag_Tag);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_Concat_4_Concat_4_2_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_B);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Add_Null_Below_New_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Null_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Null_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Concat_B);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_2_Tag);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_3_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_1_Tag);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Create_Bone_Chain_Optional_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyAddNull_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Get_Module_Metadata_4_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_1_Filter);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_Filter);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_DebugDrawSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatIsNearlyZero_Tolerance);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatGreater_B);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathIntSub_B);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DrawControlRigSpline_1_Detail);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayGetAtIndex_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Interpolate_T);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_Thickness);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Set_Transform_Weight);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathIntLess_B);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ControlRigSplineFromPoints_1_Compression);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_SamplingPrecision);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ParentConstraint_AdvancedSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_AdvancedSettings);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_ProjectTransformToNewParent_bChildInitial);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Set_Transform_1_bInitial);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_SpawnControl_OffsetSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DebugTransformMutableItemSpace_2_Mode);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_Alignment);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_2_LayeredCombineMode);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_RotationEaseType);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_If_2_False);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_Alignment);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Create_Bone_Chain_Kind);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_SetTransform_10_1_1_1_2_1_bInitial);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Type_to_Search);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_2_LimitsEnabled);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Set_Transform_Space);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Set_Transform_bInitial);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_FindItemsWithMetadataTag_NameSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Spline_Mode);
}

void FNeckVM_WorkMemory::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Head_IK_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Neck_FK_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Secondary_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Secondary_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Head_FK_Settings);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Make_Relative_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_ProjectTransformToNewParent_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Transform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Make_Relative_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ProjectTransformToNewParent_12_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Set_Transform_1_1_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Entry_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_Transform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetShapeTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Make_Relative_1_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_3_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_2_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_1_Transform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetShapeTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Interpolate_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_4_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_SetShapeTransform_Transform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_4_1_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Global_Position);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_GetShapeTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_Primary__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_Primary__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_Secondary__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_Transform_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_Transform_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Multiply_1_Multiply_1_A);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__SplineIK_template_spline);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_RigVMFunction_MathVectorMake_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Return_Output_Spline);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Return_Local_Spline_Out);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Primary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Up_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_Local_Spline_Out);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ControlRigSplineFromPoints_1_Spline);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Set_Transform_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Multiply_1_Multiply_1_1_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Multiply_1_Multiply_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathTransformTransformVector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Multiply_1_Multiply_1_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Get_Module_Metadata_4_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_Template_Spline_Out);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Return_Template_Spline_Out);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ControlRigSplineFromPoints_Spline);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_MathVectorDistance_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Multiply_1_Multiply_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_MathVectorDistance_A);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Secondary_Spline_Direction);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Entry_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Secondary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Entry_Secondary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Output_Spline);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Entry_Primary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ClosestParameterFromControlRigSpline_Position);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_If_True);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Orient_Bones_Secondary_Target);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Primary_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_PositionFromControlRigSpline_Position);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_1_WorkData);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_RigVMFunction_MathTransformArrayToSRT_Scales);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_RigVMFunction_MathTransformArrayToSRT_Rotations);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransformItemArray_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__SplineIK_aim_transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_FitChainToSplineCurveItemArray_WorkData);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__SplineIK_template_transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_RigVMFunction_MathTransformArrayToSRT_Translations);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransformItemArray_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_1_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_SetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__SplineIK_offset_positions);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_PrimaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_SecondaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_AimBoneMath_bIsInitialized);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_IK_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_Children);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_SetControlVisibility_2_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_1_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_1_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_FK_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_SetControlVisibility_2_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Controls__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_SplineIK_0_Bones__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_Entry_IK_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_Entry_FK_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_SetTransform_10_1_1_1_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayGetAtIndex_6_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ParentConstraint_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ParentConstraint_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ParentConstraint_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayIterator_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_IKFK_Visibility_IK_Controls__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_Entry_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_Entry_Children);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_ProjectTransformToNewParent_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_ProjectTransformToNewParent_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_ProjectTransformToNewParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_ProjectTransformToNewParent_1_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Entry_New_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Set_Transform_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ParentConstraint_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Entry_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_At_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_HierarchyGetParent_2_1_1_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Entry_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Return_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_Entry_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransformItemArray_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_3_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyAddNull_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_Item__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_FindItemsWithMetadataTag_1_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_1_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_3_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Neck_neck_space);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_SecondaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_2_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Neck_Start_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetChainItemArray_Chain);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransformItemArray_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Create_Bone_Chain_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetShapeTransform_1_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_1_Item__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_SetControlColor_1_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_SetControlColor_1_1_1_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Entry_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Entry_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_2_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Return_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Head_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_3_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Add_Null_Below_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_SpawnControl_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_FindItemsWithMetadataTag_2_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetChainItemArray_CachedStart);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_At_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransformItemArray_1_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_3_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_4_1_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_Item__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_PrimaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Return_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_AimBoneMath_bIsInitialized);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransformItemArray_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___At_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Entry_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_1_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_2_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_2_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Parent_Control_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_Settings_Control_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_HierarchyAddNull_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetChainItemArray_CachedEnd);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Add_Null_Above_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_At_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_HierarchyAddBone_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_SetMetadataTag_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Candidates);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Return_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FindItemsWithMetadataTag_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetTransform_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Return_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Item_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedParents);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_False__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_GetTransform_2_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Return_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___At_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Return_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Candidates);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Return_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Set_Transform_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_SetControlColor_1_1_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Return_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_3_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_2_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_SpawnControl_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FindItemsWithMetadataTag_2_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Entry_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Add_Null_Above_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Entry_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_1_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_GetShapeTransform_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, ResolveConnector_7_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FindItemsWithMetadataTag_2_1_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_2_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Return_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetMetadataTag_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Get_Module_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Entry_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SpawnAnimationChannel_2_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigDispatch_GetMetadata_2_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetParent_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Item_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedParents);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_RigVMFunction_StringPadInteger_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_Entry_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_Entry_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_Return_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_HierarchyGetParentsItemArray_CachedParents);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_HierarchyGetParentsItemArray_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_HierarchyGetParentsItemArray_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_HierarchyGetChainItemArray_CachedChain);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_Entry_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_Entry_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_FindClosestBone_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_Set_Metadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, Parent_Entry_Child);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_CollectionChildrenArray_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_1_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Entry_Ignore);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_2_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_GetShapeTransform_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Entry_Search_for);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Return_Item_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Entry_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_SetShapeTransform_CachedControlIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_controls);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___ResolveConnector_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_GetCandidates_1_Candidates);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_ignore_ctrls);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Return_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_GetTransform_4_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayDifference_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_Parents);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_GetCandidates_1_Connector);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_BranchNode_3_RigVMUnitNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Branch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_Entry_Module_Metadata_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_BranchNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_BranchNode_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_BranchNode_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayIterator_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Concat_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Control_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Branch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_SetControlColor_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Null_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_BranchNode_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Branch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, ConstructionGraph___CONSTR_Neck_prefix);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Branch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_2_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_2_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Control_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Channel);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_If_False);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Branch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Null_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Optional_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Entry_New_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_Concat_4_Concat_4_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Entry_Replace_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_Concat_4_Concat_4_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Format_Name_Concat_4_Concat_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_prefix);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigDispatch_GetMetadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_Concat_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Replace_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Replace_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigDispatch_FromString_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_1_Concat_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_1_Concat_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Create_Bone_Chain_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_BranchNode_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Replace_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Entry_Replace_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Replace_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Concat_Concat_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Concat_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_Branch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Contains_2_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_BranchNode_2_RigVMUnitNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_SetShapeTransform_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Branch_RigVMUnitNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Branch_1_RigVMUnitNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_BranchNode_4_RigVMUnitNode_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Above_Entry_New_Suffix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_SetShapeTransform_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Contains_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Control_Stack_at_Item_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_1_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_2_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_1_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Entry_Global_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_Entry_Local_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_2_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_A);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Subtract_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ClosestParameterFromControlRigSpline_U);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Debug_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayIterator_3_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Debug_Thickness);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_3_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__ColorizeControls_position);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetNum_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayIterator_3_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_2_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_3_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathIntSub_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DISPATCH_RigVMDispatch_ArrayGetNum_1_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_DISPATCH_RigVMDispatch_ArrayGetNum_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FindClosestBone_closestDistanceSoFar);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Add_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__ColorizeControls_isNegative);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_2_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Subtract_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_3_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Add_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_3_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_MathVectorDistance_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Samples_Per_Segment);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Add_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Subtract_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_DISPATCH_RigVMDispatch_ArrayIterator_2_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_ArrayIterator_2_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_ArrayIterator_3_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatMul_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayGetNum_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_RigVMFunction_MathBoolNot_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_debug);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Return_Is_Negative);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Return_Z);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Return_Y);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Return_X);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_3_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Spline_Mode);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Set_Module_Metadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathBoolOr_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_Entry_Show_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_CoreEquals_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_If_2_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_Entry_IKFK_Switch);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatIsNearlyZero_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Get_Module_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatLess_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_MathFloatGreater_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_EndsWith_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ResolveConnector_7_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_1_RigVMFunction_MathBoolAnd_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, DISPATCH_RigDispatch_GetMetadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_1_RigVMFunction_MathBoolAnd_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_If_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathIntLess_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_Entry_Initial);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Kind);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_1_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Set_Module_Metadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_Entry_Module_Metadata_NameSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Debug);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_Return_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Contains_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolAnd_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolNot_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Project_to_New_Parents_Entry_Propagate_to_Children);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_Negative);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_MathIntEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_Z_Plane);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Entry_Override);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolOr_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Create_Bone_Chain_Entry_Enable_Orient_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMFunction_MathBoolOr_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___ResolveConnector_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, GetAnimationChannel_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Less_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_Y_Plane);
	URigVMNativized::CollectObjectReference(OutDependencies, ColorizeControls_Entry_X_Plane);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_1_1_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Less_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_Stretch);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Entry_Type_to_Search);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Entry_Children);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_Attach_Skeleton);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Less_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolOr_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_FK_or_IK);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Find_first_in_Hierarchy_found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Find_first_in_Hierarchy_bad_name);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Less_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Entry_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Less_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Entry_FK_IK_Default);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Axis_to_Bool_Greater_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Entry_Kind);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_Closest_Bone_Set_Metadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Orient_Bones_Entry_Debug);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_DISPATCH_RigDispatch_CoreNotEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Add_Null_Below_Entry_Use_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Tag_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Orient_to_World);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Zero_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Add_Secondary_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_RigVMFunction_MathBoolOr_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Add_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Item_Entry_Add_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, SplineIK_Entry_Stretch);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_3_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Get_Module_Metadata_4_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Contains_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_ResolveConnector_2_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_Get_Module_Metadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FindClosestBone_MathFloatLessEqual_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, Set_IKFK_Visibility_MathBoolNot_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Tag_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Orient_to_World);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Zero_Controls);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Add_Secondary_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Add_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, Control_Stack_at_Position_Entry_Add_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Neck_Get_Module_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Neck_DISPATCH_RigVMDispatch_CoreEquals_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_Contains_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Find_first_in_Hierarchy_RigVMFunction_MathBoolNot_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Greater_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Color_Module_Controls_Less_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Found);
}

bool UNeckVM::AreUserDefinedTypeLayoutsValid() const
{
	if (!ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized::ValidateLayout())
	{
		return false;
	}
	return true;
}

const TArray<FName>& UNeckVM::GetEntryNames() const
{
	static const TArray<FName> StaticEntryNames = {
		FEntryName::Forwards_Solve, 
		FEntryName::Construction, 
		FEntryName::Connector, 
		FEntryName::Backwards_Solve 
	};
	return StaticEntryNames;
}

void UNeckVM::SetExternalVariablesInstanceData(FRigVMExtendedExecuteContext& InExecuteContext, const TArray<FRigVMExternalVariable>& InExternalVariables, bool bAllowNullMemory)
{
	TMap<FName,int32> ExternalVariableLookup;
	FVariables* Variables = SetupNativizedVariables<FVariables>(InExecuteContext);
	Variables->Module_Settings = &GetExternalVariableRef<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized>(FVariableInfo::Module_Settings_Name, FVariableInfo::Module_Settings_Type, InExternalVariables, ExternalVariableLookup);
	Variables->Head_IK_Settings = &GetExternalVariableRef<FRigUnit_HierarchyAddControlTransform_Settings>(FVariableInfo::Head_IK_Settings_Name, FVariableInfo::Head_IK_Settings_Type, InExternalVariables, ExternalVariableLookup);
	Variables->Head_FK_Settings = &GetExternalVariableRef<FRigUnit_HierarchyAddControlTransform_Settings>(FVariableInfo::Head_FK_Settings_Name, FVariableInfo::Head_FK_Settings_Type, InExternalVariables, ExternalVariableLookup);
	Variables->Neck_FK_Settings = &GetExternalVariableRef<FRigUnit_HierarchyAddControlTransform_Settings>(FVariableInfo::Neck_FK_Settings_Name, FVariableInfo::Neck_FK_Settings_Type, InExternalVariables, ExternalVariableLookup);
	Variables->FK_IK_Default = &GetExternalVariableRef<bool>(FVariableInfo::FK_IK_Default_Name, FVariableInfo::FK_IK_Default_Type, InExternalVariables, ExternalVariableLookup);
	Variables->Local_Spline_Out = &GetExternalVariableRef<FControlRigSpline>(FVariableInfo::Local_Spline_Out_Name, FVariableInfo::Local_Spline_Out_Type, InExternalVariables, ExternalVariableLookup);
	Variables->Template_Spline_Out = &GetExternalVariableRef<FControlRigSpline>(FVariableInfo::Template_Spline_Out_Name, FVariableInfo::Template_Spline_Out_Type, InExternalVariables, ExternalVariableLookup);
}

bool UNeckVM::InitializeInstance(FRigVMExtendedExecuteContext& InExecuteContext, bool bCopyMemory)
{
	ApplyPendingLocalizedRegistry();
	InExecuteContext.WorkMemoryStorage.InitializeFromNativeStruct(FNeckVM_WorkMemory::StaticStruct());
	if (bCopyMemory)
	{
		FNeckVM_WorkMemory::StaticStruct()->CopyScriptStruct(InExecuteContext.WorkMemoryStorage.GetContainerPtr(), DefaultWorkMemoryStorage.GetContainerPtr());
	}
	InExecuteContext.UpdateInstanceMemory(GetLiteralMemory());
	InExecuteContext.VMHash = GetVMHash();
	InExecuteContext.Frame->LazyBranchExecuteState.Reset();
	InExecuteContext.Frame->LazyBranchExecuteState.SetNumZeroed(211);
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 149).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_149.Initialize();
	// Initialize extracted callable work memory for SplineIK_523edc0b_8a005271 (callsite at instruction 171).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->SplineIK_523edc0b_8a005271_Work_171.Initialize();
	// Initialize extracted callable work memory for Project_to_New_Parents_71a52686_0f5bffa2 (callsite at instruction 173).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Project_to_New_Parents_71a52686_0f5bffa2_Work_173.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 189).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_189.Initialize();
	// Initialize extracted callable work memory for Set_IKFK_Visibility_2cfc91e6_34b5fc0e (callsite at instruction 194).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Set_IKFK_Visibility_2cfc91e6_34b5fc0e_Work_194.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 199).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_199.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 213).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_213.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 235).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_235.Initialize();
	// Initialize extracted callable work memory for Add_Null_Above_04af4da2_bbcd5bb5 (callsite at instruction 293).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Add_Null_Above_04af4da2_bbcd5bb5_Work_293.Initialize();
	// Initialize extracted callable work memory for Control_Stack_at_Position_c073e5b5_d7bcefe2 (callsite at instruction 333).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Control_Stack_at_Position_c073e5b5_d7bcefe2_Work_333.Initialize();
	// Initialize extracted callable work memory for Orient_Bones_38a0dbcb_d70e04fd (callsite at instruction 453).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Orient_Bones_38a0dbcb_d70e04fd_Work_453.Initialize();
	// Initialize extracted callable work memory for FindClosestBone_80a83017_86dab4e6 (callsite at instruction 496).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->FindClosestBone_80a83017_86dab4e6_Work_496.Initialize();
	// Initialize extracted callable work memory for ColorizeControls_72aa1e0e_9479917d (callsite at instruction 652).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->ColorizeControls_72aa1e0e_9479917d_Work_652.Initialize();
	// Initialize extracted callable work memory for Create_Bone_Chain_f5195166_52799948 (callsite at instruction 673).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Create_Bone_Chain_f5195166_52799948_Work_673.Initialize();
	// Initialize extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 691).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Control_Stack_at_Item_9ba18fc2_dee584a8_Work_691.Initialize();
	// Initialize extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 696).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Control_Stack_at_Item_9ba18fc2_dee584a8_Work_696.Initialize();
	// Initialize extracted callable work memory for Add_Null_Above_04af4da2_bbcd5bb5 (callsite at instruction 713).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Add_Null_Above_04af4da2_bbcd5bb5_Work_713.Initialize();
	// Initialize extracted callable work memory for Add_Null_Below_e1ea8967_1ad505cf (callsite at instruction 720).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Add_Null_Below_e1ea8967_1ad505cf_Work_720.Initialize();
	// Initialize extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 727).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Control_Stack_at_Item_9ba18fc2_dee584a8_Work_727.Initialize();
	// Initialize extracted callable work memory for Scale_Module_Controls_08834c22_8d4cb142 (callsite at instruction 759).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Scale_Module_Controls_08834c22_8d4cb142_Work_759.Initialize();
	// Initialize extracted callable work memory for Color_Module_Controls_d3c16e96_6ff05409 (callsite at instruction 776).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Color_Module_Controls_d3c16e96_6ff05409_Work_776.Initialize();
	// Initialize extracted callable work memory for Set_Closest_Bone_417ed482_bec72bba (callsite at instruction 780).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Set_Closest_Bone_417ed482_bec72bba_Work_780.Initialize();
	// Initialize extracted callable work memory for Set_Closest_Bone_417ed482_bec72bba (callsite at instruction 783).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Set_Closest_Bone_417ed482_bec72bba_Work_783.Initialize();
	// Initialize extracted callable work memory for FWD_Neck_a82a5929_01f27ec6 (callsite at instruction 932).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->FWD_Neck_a82a5929_01f27ec6_Work_932.Initialize();
	// Initialize extracted callable work memory for CONSTR_Neck_a67aa9e6_3adcfe0f (callsite at instruction 936).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->CONSTR_Neck_a67aa9e6_3adcfe0f_Work_936.Initialize();
	// Initialize extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 942).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Connect_to_Module_Metadata_a86fa811_7638493a_Work_942.Initialize();
	// Initialize extracted callable work memory for Find_first_in_Hierarchy_4591d800_441c2cab (callsite at instruction 960).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Find_first_in_Hierarchy_4591d800_441c2cab_Work_960.Initialize();
	// Initialize extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 974).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Connect_to_Module_Metadata_a86fa811_7638493a_Work_974.Initialize();
	// Initialize extracted callable work memory for Find_first_in_Hierarchy_4591d800_441c2cab (callsite at instruction 992).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Find_first_in_Hierarchy_4591d800_441c2cab_Work_992.Initialize();
	// Initialize extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1006).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Connect_to_Module_Metadata_a86fa811_7638493a_Work_1006.Initialize();
	// Initialize extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1007).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Connect_to_Module_Metadata_a86fa811_7638493a_Work_1007.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1027).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1027.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1037).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1037.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1038).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1038.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1039).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1039.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1046).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1046.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1047).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1047.Initialize();
	// Initialize extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 1048).
	static_cast<FNeckVM_WorkMemory*>(InExecuteContext.WorkMemoryStorage.GetContainerPtr())->Parent_ab59ad2c_487d523a_Work_1048.Initialize();
	return true;
}
 
ERigVMExecuteResult UNeckVM::ExecuteVM(FRigVMExtendedExecuteContext& InExecuteContext, const FName& InEntryName)
{
	const FRigVMMemoryStorageStruct* CurrentLiteralMemoryStorage = GetMemoryByType(InExecuteContext, ERigVMMemoryType::Literal);
	const FRigVMMemoryStorageStruct* CurrentWorkMemoryStorage = GetMemoryByType(InExecuteContext, ERigVMMemoryType::Work);
	check(CurrentLiteralMemoryStorage && CurrentLiteralMemoryStorage->IsValid());
	check(CurrentWorkMemoryStorage && CurrentWorkMemoryStorage->IsValid());
	check(CurrentLiteralMemoryStorage->GetStruct() == FNeckVM_LiteralMemory::StaticStruct());
	check(CurrentWorkMemoryStorage->GetStruct() == FNeckVM_WorkMemory::StaticStruct());
 
 	FContext Context(InExecuteContext, GetPublicContext<FControlRigExecuteContext>(InExecuteContext, 1054, 20, InEntryName));
	Context.Literal = static_cast<const FLiteral*>(CurrentLiteralMemoryStorage->GetContainerPtr());
	Context.Work = static_cast<FWork*>(CurrentWorkMemoryStorage->GetContainerPtr());
	Context.Variables = GetNativizedVariables<FVariables>(InExecuteContext);

#if WITH_EDITOR
	TSharedPtr<TGuardValue<FRigVMDebugInfo*>> GuardStrongDebugInfo;
	const TWeakPtr<FRigVMDebugInfo>& WeakDebugInfo = Context.ExecuteContext.GetRigVMDebugInfoWeak();
	if (WeakDebugInfo.IsValid())
	{
		if (FRigVMDebugInfo* CurrentDebugInfo = WeakDebugInfo.Pin().Get())
		{
			GuardStrongDebugInfo = MakeShared<TGuardValue<FRigVMDebugInfo*>>(Context.ExecuteContext.DebugInfoStrong, CurrentDebugInfo);
			CurrentDebugInfo->BeginExecution();
		}
	}
#endif

	SetupInstructionTracking(Context.ExecuteContext, 1054, 20, InEntryName);
	StartProfiling(Context.ExecuteContext);
	(void)SetInstructionIndex(Context, INDEX_NONE);
	ERigVMExecuteResult EntryResult = InvokeEntryByName(Context, InEntryName);
	StopProfiling(Context.ExecuteContext);
	Context.PublicContext.MarkExecutionCompleted();
	return EntryResult;
}

const FVector& UNeckVM::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& UNeckVM::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FVector& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__3(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__3(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& UNeckVM::Resolve_PropertyPath_TArray_FRigElementKey__3(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[3];
	return Value_1;
}

const FQuat& UNeckVM::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& UNeckVM::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FName& UNeckVM::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& UNeckVM::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const EControlRigVectorKind& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& UNeckVM::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& UNeckVM::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& UNeckVM::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& UNeckVM::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const double& UNeckVM::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& UNeckVM::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& UNeckVM::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& UNeckVM::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& UNeckVM::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FName& UNeckVM::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& UNeckVM::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.Prefix_20_9FB234E04294BF8728C826BB7A5A144F;
	return Value_1;
}

ERigVMExecuteResult UNeckVM::RunBlock_0171_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 946); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0172_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 947); // Run Instructions
	if (const ERigVMExecuteResult Result = RunBlock_0209_RunInstructions(Context); Result != ERigVMExecuteResult::Succeeded) return Result;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 948); // Execute
	if (!Invoke_RigVMDispatch_CoreEquals_018(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Connector,
		Context.Literal->ConstructionGraph___CONSTR_Neck_Neck_Start_Connector,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_Result
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 949); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 950); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_Result, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 951); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0174_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0175_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 972); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0174_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 952); // Run Instructions
	if (const ERigVMExecuteResult Result = RunBlock_0209_RunInstructions(Context); Result != ERigVMExecuteResult::Succeeded) return Result;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 953); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 954); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		if (!Invoke_RigVMDispatch_ArrayIterator_000(Context,
			Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Candidates,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Index,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Count,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Ratio,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun
		)) return ERigVMExecuteResult::Failed;

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 955); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_BlockToRun == FBlockName::ExecuteContext)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0177_ExecuteContext(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 970); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0175_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 971); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0177_ExecuteContext(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 956); // Begin Block
	BeginLoopSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Count, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Index);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 957); // Execute
	FRigUnit_ResolveConnector::StaticExecute(Context.PublicContext, Context.Literal->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Result, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_bIsConnected);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 958); // Execute
	FRigUnit_HierarchyGetParentsItemArray::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Result, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Literal->Parent_Set_Transform_bInitial, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_Parents, GetOperandSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_CachedParents));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 959); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_Parents,
		Context.Literal->SplineIK_ArrayGetAtIndex_2_Index,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 960); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_960(Context);
		FRigUnit_Find_first_in_Hierarchy_4591d800_441c2cab::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Type_to_Search, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Item_Found, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore, Context.Work->Find_first_in_Hierarchy_4591d800_441c2cab_Work_960);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 961); // Execute
	if (!Invoke_RigVMDispatch_CoreEquals_018(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Item_Found,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_Result
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 962); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 963); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_Result, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 964); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0179_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0180_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 968); // End Block
	EndLoopSlice(Context);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 969); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0179_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 965); // Execute
	FRigUnit_SetDefaultMatch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_Element);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 966); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0180_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 967); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0182_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 978); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0183_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 979); // Run Instructions
	if (const ERigVMExecuteResult Result = RunBlock_0210_RunInstructions(Context); Result != ERigVMExecuteResult::Succeeded) return Result;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 980); // Execute
	if (!Invoke_RigVMDispatch_CoreEquals_018(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Connector,
		Context.Literal->ConstructionGraph___CONSTR_Neck_Head_Connector,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_1_Result
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 981); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 982); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_2_1_1_1_Result, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 983); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0185_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_1_1_1_1_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0186_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1004); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0185_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 984); // Run Instructions
	if (const ERigVMExecuteResult Result = RunBlock_0210_RunInstructions(Context); Result != ERigVMExecuteResult::Succeeded) return Result;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 985); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 986); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		if (!Invoke_RigVMDispatch_ArrayIterator_000(Context,
			Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Candidates,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Index,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Count,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Ratio,
			Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun
		)) return ERigVMExecuteResult::Failed;

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 987); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_BlockToRun == FBlockName::ExecuteContext)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0188_ExecuteContext(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1002); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0186_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1003); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0188_ExecuteContext(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 988); // Begin Block
	BeginLoopSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Count, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Index);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 989); // Execute
	FRigUnit_ResolveConnector::StaticExecute(Context.PublicContext, Context.Literal->RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_Result, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_bIsConnected);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 990); // Execute
	FRigUnit_HierarchyGetParentsItemArray::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___ResolveConnector_2_1_Result, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Literal->Parent_Set_Transform_bInitial, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_Parents, GetOperandSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_CachedParents));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 991); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___HierarchyGetParentsItemArray_1_Parents,
		Context.Literal->SplineIK_ArrayGetAtIndex_2_Index,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 992); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_992(Context);
		FRigUnit_Find_first_in_Hierarchy_4591d800_441c2cab::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Type_to_Search, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Item_Found, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Search_for, Context.Literal->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore, Context.Work->Find_first_in_Hierarchy_4591d800_441c2cab_Work_992);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 993); // Execute
	if (!Invoke_RigVMDispatch_CoreEquals_018(Context,
		Context.Work->RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Item_Found,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element,
		Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_1_Result
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 994); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 995); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_1_Result, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 996); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0190_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_1_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0191_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1000); // End Block
	EndLoopSlice(Context);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1001); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0190_True(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 997); // Execute
	FRigUnit_SetDefaultMatch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_ArrayIterator_4_1_1_1_Element);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 998); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0191_False(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 999); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0193_ExecuteContext(
	FContext& Context
) { 
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1025); // Begin Block
	BeginLoopSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count, Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1026); // Execute
	if (!Invoke_RigDispatch_GetMetadata_024(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element,
		Context.Literal->Set_Closest_Bone_Set_Metadata_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Cache,
		Context.Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1027); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1027(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_2_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1027);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1028); // End Block
	EndLoopSlice(Context);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1029); // Jump Backward
	// Jump Backward: Nothing to do here

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0209_RunInstructions(
	FContext& Context
) { 
	if (!Context.ExecuteContext.Frame->LazyBranchExecuteState[209].RequiresExecute(Context.ExecuteContext.GetSliceHash(), Context.ExecuteContext.GetHashForLazyBranch()))
	{ 
		return ERigVMExecuteResult::Succeeded;
	}
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1052); // Execute
	FRigUnit_GetCandidates::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Connector, Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_Candidates);

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::RunBlock_0210_RunInstructions(
	FContext& Context
) { 
	if (!Context.ExecuteContext.Frame->LazyBranchExecuteState[210].RequiresExecute(Context.ExecuteContext.GetSliceHash(), Context.ExecuteContext.GetHashForLazyBranch()))
	{ 
		return ERigVMExecuteResult::Succeeded;
	}
	FRigVMNativizedCallstackGuard CallstackGuard(Context);
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1053); // Execute
	FRigUnit_GetCandidates::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Connector, Context.Work->RigVMModel_Connector_Event_Graph___GetCandidates_1_1_1_1_Candidates);

	return ERigVMExecuteResult::Succeeded;
}

ERigVMExecuteResult UNeckVM::ExecuteEntry_Forwards_Solve(FContext& Context)
{ 
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 914); // Execute
	FRigUnit_BeginExecution::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 915); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_2_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->FindItemsWithMetadataTag_1_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 916); // Execute
	if (!Invoke_RigDispatch_GetModuleMetadata_019(Context,
		Context.Literal->FWD_Neck_Get_Module_Metadata_1_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Literal->FWD_Neck_Get_Module_Metadata_2_2_Default,
		Context.Work->Get_Module_Metadata_1_Value,
		Context.Work->Get_Module_Metadata_1_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 917); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_1_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->FindItemsWithMetadataTag_2_1_1_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 918); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->FindItemsWithMetadataTag_2_1_1_Items,
		Context.Literal->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index,
		Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 919); // Execute
	FRigUnit_ResolveConnector::StaticExecute(Context.PublicContext, Context.Literal->ResolveConnector_7_1_Connector, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->ResolveConnector_7_1_Result, Context.Work->ResolveConnector_7_1_bIsConnected);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 920); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->ResolveConnector_7_1_Result), Context.Work->GetAnimationChannel_Control);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 921); // Execute
	if (!Invoke_RigDispatch_GetMetadata_025(Context,
		Context.Work->ResolveConnector_7_1_Result,
		Context.Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Work->DISPATCH_RigDispatch_GetMetadata_2_Cache,
		Context.Literal->Add_Null_Above_Replace_New,
		Context.Work->DISPATCH_RigDispatch_GetMetadata_2_Value,
		Context.Work->DISPATCH_RigDispatch_GetMetadata_2_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 922); // Execute
	FRigUnit_GetBoolAnimationChannel::StaticExecute(Context.PublicContext, Context.Work->GetAnimationChannel_Value, Context.Work->GetAnimationChannel_Control, Context.Work->DISPATCH_RigDispatch_GetMetadata_2_Value, Context.Literal->Parent_Set_Transform_bInitial, GetOperandSlice(Context, Context.Work->GetAnimationChannel_CachedChannelKey), GetOperandSlice(Context, Context.Work->GetAnimationChannel_CachedChannelHash));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 923); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_1_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->FindItemsWithMetadataTag_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 924); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->FindItemsWithMetadataTag_Items,
		Context.Literal->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index,
		Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 925); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element), Context.Work->GetAnimationChannel_1_Control);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 926); // Execute
	FRigUnit_GetBoolAnimationChannel::StaticExecute(Context.PublicContext, Context.Work->GetAnimationChannel_1_Value, Context.Work->GetAnimationChannel_1_Control, Context.Literal->CONSTR_Neck_SpawnAnimationChannel_2_Name, Context.Literal->Parent_Set_Transform_bInitial, GetOperandSlice(Context, Context.Work->GetAnimationChannel_1_CachedChannelKey), GetOperandSlice(Context, Context.Work->GetAnimationChannel_1_CachedChannelHash));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 927); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_2_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->FindItemsWithMetadataTag_2_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 928); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->FindItemsWithMetadataTag_2_Items,
		Context.Literal->SplineIK_ArrayGetAtIndex_2_Index,
		Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 929); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element), Context.Work->GetAnimationChannel_2_Control);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 930); // Execute
	FRigUnit_GetBoolAnimationChannel::StaticExecute(Context.PublicContext, Context.Work->GetAnimationChannel_2_Value, Context.Work->GetAnimationChannel_2_Control, Context.Literal->CONSTR_Neck_SpawnAnimationChannel_2_Name, Context.Literal->Parent_Set_Transform_bInitial, GetOperandSlice(Context, Context.Work->GetAnimationChannel_2_CachedChannelKey), GetOperandSlice(Context, Context.Work->GetAnimationChannel_2_CachedChannelHash));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 931); // Execute
	FRigVMFunction_MathBoolOr::StaticExecute(Context.PublicContext, Context.Work->GetAnimationChannel_1_Value, Context.Work->GetAnimationChannel_2_Value, Context.Work->RigVMFunction_MathBoolOr_Result);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 932); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_932(Context);
		FRigUnit_FWD_Neck_a82a5929_01f27ec6::StaticExecute(Context.PublicContext, Context.Work->FindItemsWithMetadataTag_1_Items, Context.Work->Get_Module_Metadata_1_Value, Context.Work->DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element, Context.Work->GetAnimationChannel_Value, Context.Literal->FWD_Neck_Get_Module_Metadata_2_2_Default, Context.Work->RigVMFunction_MathBoolOr_Result, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->FWD_Neck_a82a5929_01f27ec6_Work_932);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 933); // Exit
	return ERigVMExecuteResult::Succeeded;

}

ERigVMExecuteResult UNeckVM::ExecuteEntry_Construction(FContext& Context)
{ 
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 934); // Execute
	FRigUnit_PrepareForExecution::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 935); // Copy
	Copy(Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(*Context.Variables->Module_Settings), Context.Work->ConstructionGraph___CONSTR_Neck_prefix);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 936); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_936(Context);
		FRigUnit_CONSTR_Neck_a67aa9e6_3adcfe0f::StaticExecute(Context.PublicContext, Context.Literal->ConstructionGraph___CONSTR_Neck_Neck_Start_Connector, Context.Literal->ConstructionGraph___CONSTR_Neck_Head_Connector, Context.Literal->ConstructionGraph___CONSTR_Neck_Parent_Control_Connector, Context.Literal->ResolveConnector_7_1_Connector, Context.Work->ConstructionGraph___CONSTR_Neck_prefix, *Context.Variables->Head_IK_Settings, *Context.Variables->Neck_FK_Settings, *Context.Variables->Head_FK_Settings, Context.Work->ConstructionGraph___CONSTR_Neck_Local_Spline_Out, Context.Work->ConstructionGraph___CONSTR_Neck_Template_Spline_Out, *Context.Variables->FK_IK_Default, *Context.Variables->Module_Settings, Context.Work->CONSTR_Neck_a67aa9e6_3adcfe0f_Work_936);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 937); // Copy
	Copy(Context.Work->ConstructionGraph___CONSTR_Neck_Local_Spline_Out, *Context.Variables->Local_Spline_Out);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 938); // Copy
	Copy(Context.Work->ConstructionGraph___CONSTR_Neck_Template_Spline_Out, *Context.Variables->Template_Spline_Out);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 939); // Exit
	return ERigVMExecuteResult::Succeeded;

}

ERigVMExecuteResult UNeckVM::ExecuteEntry_Connector(FContext& Context)
{ 
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 940); // Execute
	FRigUnit_ConnectorExecution::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 941); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 942); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_942(Context);
		FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a::StaticExecute(Context.PublicContext, Context.Literal->ConstructionGraph___CONSTR_Neck_Neck_Start_Connector, Context.Literal->CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_B, Context.Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Found, Context.Work->Connect_to_Module_Metadata_a86fa811_7638493a_Work_942);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 943); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 944); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Found, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 945); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0171_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0172_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 973); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 974); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_974(Context);
		FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a::StaticExecute(Context.PublicContext, Context.Literal->ConstructionGraph___CONSTR_Neck_Head_Connector, Context.Literal->CONSTR_Neck_Control_Stack_at_Item_1_Name, Context.Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Found, Context.Work->Connect_to_Module_Metadata_a86fa811_7638493a_Work_974);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 975); // Zero
	Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 976); // Execute
	while(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		FRigVMFunction_ControlFlowBranch::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Found, Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun);

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 977); // Jump to Branch
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun == FBlockName::True)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0182_True(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
		if(Context.Work->RigVMModel_Connector_Event_Graph___RigVMFunction_ControlFlowBranch_3_1_BlockToRun == FBlockName::False)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0183_False(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1005); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1006); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1006(Context);
		FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a::StaticExecute(Context.PublicContext, Context.Literal->ConstructionGraph___CONSTR_Neck_Parent_Control_Connector, Context.Literal->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Module_Metadata_Name, Context.Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Found, Context.Work->Connect_to_Module_Metadata_a86fa811_7638493a_Work_1006);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1007); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1007(Context);
		FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a::StaticExecute(Context.PublicContext, Context.Literal->ResolveConnector_7_1_Connector, Context.Literal->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name, Context.Literal->Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace, Context.Work->RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Found, Context.Work->Connect_to_Module_Metadata_a86fa811_7638493a_Work_1007);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1008); // Exit
	return ERigVMExecuteResult::Succeeded;

}

ERigVMExecuteResult UNeckVM::ExecuteEntry_Backwards_Solve(FContext& Context)
{ 
	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1009); // Execute
	FRigUnit_InverseExecution::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1010); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1011); // Execute
	if (!Invoke_RigDispatch_GetModuleMetadata_023(Context,
		Context.Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1012); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_1_Value), Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Control);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1013); // Execute
	if (!Invoke_RigDispatch_GetModuleMetadata_023(Context,
		Context.Literal->CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1014); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Value), Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Channel);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1015); // Execute
	FRigUnit_SetBoolAnimationChannel::StaticExecute(Context.PublicContext, Context.Literal->Parent_Set_Transform_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Control, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_Channel, Context.Literal->Parent_Set_Transform_bInitial, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelKey), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_CachedChannelHash));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1016); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_2_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1017); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_Items,
		Context.Literal->SplineIK_ArrayGetAtIndex_2_Index,
		Context.Work->RigVMModel_Backwards_Solve_Graph___At_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1018); // Copy
	Copy(Resolve_PropertyPath_FRigElementKey_Name(Context.Work->RigVMModel_Backwards_Solve_Graph___At_Element), Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_Control);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1019); // Execute
	FRigUnit_SetBoolAnimationChannel::StaticExecute(Context.PublicContext, Context.Literal->Parent_Set_Transform_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_Control, Context.Literal->CONSTR_Neck_SpawnAnimationChannel_2_Name, Context.Literal->Parent_Set_Transform_bInitial, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelKey), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___SetAnimationChannel_2_CachedChannelHash));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1020); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1021); // Execute
	if (!Invoke_RigDispatch_GetModuleMetadata_019(Context,
		Context.Literal->FWD_Neck_Get_Module_Metadata_2_2_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Literal->FWD_Neck_Get_Module_Metadata_2_2_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1022); // Zero
	Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1023); // Execute
	while(Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
		if (!Invoke_RigVMDispatch_ArrayIterator_000(Context,
			Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Module_Metadata_Value,
			Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element,
			Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index,
			Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count,
			Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio,
			Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun
		)) return ERigVMExecuteResult::Failed;

		RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1024); // Jump to Branch
		if(Context.Work->RigVMModel_Backwards_Solve_Graph___DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun == FBlockName::ExecuteContext)
		{ 
			if (const ERigVMExecuteResult Result = RunBlock_0193_ExecuteContext(Context); Result != ERigVMExecuteResult::Succeeded) return Result;
		}
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1030); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1031); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1032); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_2_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_1_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1033); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_1_Items,
		Context.Literal->FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index,
		Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1034); // Execute
	FRigUnit_HierarchyGetParent::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_CachedParent));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1035); // Execute
	FRigUnit_HierarchyGetParent::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_Parent, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_CachedParent));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1036); // Execute
	if (!Invoke_RigDispatch_GetMetadata_024(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element,
		Context.Literal->Set_Closest_Bone_Set_Metadata_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Cache,
		Context.Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1037); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1037(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_1_Parent, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1037);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1038); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1038(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_2_Parent, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1038);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1039); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1039(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_1_Element, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1039);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1040); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1041); // Execute
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(Context.PublicContext, Context.Literal->CONSTR_Neck_SetMetadataTag_2_Tag, Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace, Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_Items);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1042); // Execute
	if (!Invoke_RigVMDispatch_ArrayGetAtIndex_003(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___FindItemsWithMetadataTag_1_1_Items,
		Context.Literal->SplineIK_ArrayGetAtIndex_2_Index,
		Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_Element
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1043); // Execute
	FRigUnit_HierarchyGetParent::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_Element, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_CachedParent));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1044); // Execute
	FRigUnit_HierarchyGetParent::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent, Context.Literal->Control_Stack_at_Position_Set_Transform_1_bInitial, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_Parent, GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedChild), GetOperandSlice(Context, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_CachedParent));

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1045); // Execute
	if (!Invoke_RigDispatch_GetMetadata_024(Context,
		Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_Element,
		Context.Literal->Set_Closest_Bone_Set_Metadata_Name,
		Context.Literal->FWD_Neck_FindItemsWithMetadataTag_NameSpace,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Cache,
		Context.Literal->FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value,
		Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Found
	)) return ERigVMExecuteResult::Failed;

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1046); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1046(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_1_Parent, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1046);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1047); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1047(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___HierarchyGetParent_Parent, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1047);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1048); // Invoke Callable
	{
		FRigVMNativizedCallstackGuard CallstackGuard_1048(Context);
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(Context.PublicContext, Context.Work->RigVMModel_Backwards_Solve_Graph___At_1_Element, Context.Work->RigVMModel_Backwards_Solve_Graph___Get_Metadata_1_Value, Context.Work->Parent_ab59ad2c_487d523a_Work_1048);
	}

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1049); // Execute
	FRigVMFunction_Sequence::StaticExecute(Context.PublicContext);

	RIGVMNATIVIZED_SET_INSTRUCTION_INDEX(Context, 1050); // Exit
	return ERigVMExecuteResult::Succeeded;

}

ERigVMExecuteResult UNeckVM::InvokeEntryByName(FContext& Context, const FName& InEntryName)
{
	if(!CanExecuteEntry(Context.ExecuteContext, InEntryName, false)) { return ERigVMExecuteResult::Failed; }
 
	FEntryExecuteGuard EntryExecuteGuard(Context.ExecuteContext.EntriesBeingExecuted, FindEntry(InEntryName));
	if (InEntryName == FEntryName::Forwards_Solve) return ExecuteEntry_Forwards_Solve(Context);
	if (InEntryName == FEntryName::Construction) return ExecuteEntry_Construction(Context);
	if (InEntryName == FEntryName::Connector) return ExecuteEntry_Connector(Context);
	if (InEntryName == FEntryName::Backwards_Solve) return ExecuteEntry_Backwards_Solve(Context);
 
	return ERigVMExecuteResult::Failed;
}