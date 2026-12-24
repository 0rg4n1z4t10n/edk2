## @file
# OvmfPkg DSC file used to build host-based unit tests.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME           = OvmfPkgHostTest
  PLATFORM_GUID           = 0E8A0937-E3C2-4416-B3D4-20293558DE86
  PLATFORM_VERSION        = 0.1
  DSC_SPECIFICATION       = 0x00010005
  OUTPUT_DIRECTORY        = Build/OvmfPkg/HostTest
  SUPPORTED_ARCHITECTURES = IA32|X64|AARCH64
  BUILD_TARGETS           = NOOPT
  SKUID_IDENTIFIER        = DEFAULT

  #
  # OvmfPkg doesn't pass this check, and PlatformBuildLib.py disables it too.
  #
  DEFINE DISABLE_DEBUG_MACRO_CHECK = TRUE

!include UnitTestFrameworkPkg/UnitTestFrameworkPkgHost.dsc.inc

[LibraryClasses.common.HOST_APPLICATION]
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  VirtioLib|OvmfPkg/Library/VirtioLib/VirtioLib.inf

[Components]
  #
  # Build HOST_APPLICATIONs that test OvmfPkg drivers
  #
  OvmfPkg/VirtioSerialDxe/GoogleTest/VirtioSerialDxeGoogleTest.inf
