/** Unattended test of VirtioSerialDxe on whatever virtio console the VMM offers.
    Loads \Virtio10.efi and \VirtioSerialDxe.efi from its own volume if they are there.
    Each round per port: ROWS numbered lines out, 3 s of numbered input, then the driver is
    stopped and started again. Results go to the console, \VSER.TXT and the port itself. **/
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SerialIo.h>
#include <Protocol/VirtioDevice.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/LoadedImage.h>

#define ROUNDS 3
#define ROWS   300

STATIC EFI_FILE_PROTOCOL  *mRoot;
STATIC EFI_FILE_PROTOCOL  *mLog;

STATIC VOID EFIAPI Log (IN CONST CHAR8 *Format, ...) {
  VA_LIST Args; CHAR8 Text[400]; UINTN Size;
  VA_START (Args, Format); Size = AsciiVSPrint (Text, sizeof Text, Format, Args); VA_END (Args);
  Print (L"VSER %a\n", Text);
  if (mLog != NULL) {
    mLog->Write (mLog, &Size, Text); Size = 2; mLog->Write (mLog, &Size, "\r\n"); mLog->Flush (mLog);
  }
}

STATIC BOOLEAN IsChild (EFI_DEVICE_PATH_PROTOCOL *Parent, EFI_DEVICE_PATH_PROTOCOL *Path) {
  UINTN Size;
  if ((Parent == NULL) || (Path == NULL)) return FALSE;
  Size = GetDevicePathSize (Parent) - END_DEVICE_PATH_LENGTH;
  return (GetDevicePathSize (Path) > Size + END_DEVICE_PATH_LENGTH) && (CompareMem (Parent, Path, Size) == 0);
}

STATIC VOID LoadDriver (EFI_HANDLE Image, EFI_HANDLE Volume, CHAR16 *Name) {
  EFI_FILE_PROTOCOL *File; EFI_HANDLE Driver = NULL; EFI_STATUS Status;
  if ((mRoot == NULL) || EFI_ERROR (mRoot->Open (mRoot, &File, Name, EFI_FILE_MODE_READ, 0))) return;
  File->Close (File);
  Status = gBS->LoadImage (FALSE, Image, FileDevicePath (Volume, Name), NULL, 0, &Driver);
  if (!EFI_ERROR (Status)) Status = gBS->StartImage (Driver, NULL, NULL);
  Log ("load %s: %r", Name, Status);
}

STATIC VOID ConnectAll (VOID) {
  EFI_HANDLE *H; UINTN N, I;
  if (EFI_ERROR (gBS->LocateHandleBuffer (AllHandles, NULL, NULL, &N, &H))) return;
  for (I = 0; I < N; I++) gBS->ConnectController (H[I], NULL, NULL, TRUE);
  FreePool (H);
}

STATIC BOOLEAN Output (EFI_SERIAL_IO_PROTOCOL *S, CHAR8 *Text) {
  UINTN Size, Left = AsciiStrLen (Text); UINT32 Control; EFI_STATUS Status;
  while (Left > 0) {
    Size = Left; Status = S->Write (S, &Size, Text);
    if (EFI_ERROR (Status) || (Size == 0)) return FALSE;
    Text += Size; Left -= Size;
  }
  return !EFI_ERROR (S->GetControl (S, &Control));
}

STATIC VOID Input (EFI_SERIAL_IO_PROTOCOL *S, CHAR8 *Summary, UINTN Max) {
  UINTN I, Size, Len = 0, Lines = 0, Bad = 0, Bytes = 0; UINT32 Control; CHAR8 C, Line[64]; UINTN Last = 0; BOOLEAN Synced = FALSE;
  for (I = 0; I < 3000; I++) {
    for ( ; ;) {
      if (EFI_ERROR (S->GetControl (S, &Control)) || (Control & EFI_SERIAL_INPUT_BUFFER_EMPTY)) break;
      Size = 1; if (EFI_ERROR (S->Read (S, &Size, &C)) || (Size == 0)) break;
      Bytes++;
      if (C == '\r') continue;
      if (C != '\n') { if (Len < sizeof Line - 1) Line[Len++] = C; continue; }
      Line[Len] = 0; Len = 0;
      if (!Synced) { Synced = TRUE; Last = 0; continue; }
      if ((AsciiStrLen (Line) != 11) || (AsciiStrnCmp (Line, "HOST-", 5) != 0)) { Bad++; continue; }
      Size = AsciiStrDecimalToUintn (Line + 5);
      if ((Last != 0) && (Size != Last + 1)) Bad++;
      Last = Size; Lines++;
    }
    gBS->Stall (1000);
  }
  AsciiSPrint (Summary, Max, "input %d bytes, %d lines in order, %d bad", Bytes, Lines, Bad);
}

STATIC UINTN Round (EFI_HANDLE Device, UINTN R) {
  EFI_HANDLE *H; UINTN N, I, K, Ports = 0; EFI_SERIAL_IO_PROTOCOL *S; CHAR8 Text[200]; BOOLEAN Ok;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSerialIoProtocolGuid, NULL, &N, &H))) return 0;
  for (I = 0; I < N; I++) {
    if (!IsChild (DevicePathFromHandle (Device), DevicePathFromHandle (H[I]))) continue;
    gBS->DisconnectController (H[I], NULL, NULL);
    if (EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiSerialIoProtocolGuid, (VOID **)&S))) continue;
    Ports++;
    AsciiSPrint (Text, sizeof Text, "\r\nVSER-BEGIN round %d\r\n", R); Ok = Output (S, Text);
    for (K = 0; K < ROWS; K++) {
      AsciiSPrint (Text, sizeof Text, "R%d-%04d-abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-%04x\r\n", R, K, (K * 7919 + R) & 0xffff);
      Ok = Ok && Output (S, Text); gBS->Stall (200);
    }
    Input (S, Text, 150);
    Log ("round %d %s: write %a, %a", R, ConvertDevicePathToText (DevicePathFromHandle (H[I]), FALSE, FALSE), Ok ? "ok" : "FAILED", Text);
    Output (S, "VSER-END "); Output (S, Text); Output (S, "\r\n");
  }
  FreePool (H);
  return Ports;
}

EFI_STATUS EFIAPI VserMain (IN EFI_HANDLE Image, IN EFI_SYSTEM_TABLE *SystemTable) {
  EFI_LOADED_IMAGE_PROTOCOL *Loaded; EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs; EFI_HANDLE *H; UINTN N, I, R, Found = 0; VIRTIO_DEVICE_PROTOCOL *V; UINT64 Features; EFI_STATUS Status;
  gBS->SetWatchdogTimer (0, 0, 0, NULL);
  if (!EFI_ERROR (gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded)) &&
      !EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) &&
      !EFI_ERROR (Fs->OpenVolume (Fs, &mRoot))) {
    if (!EFI_ERROR (mRoot->Open (mRoot, &mLog, L"\\VSER.TXT", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) mLog->Delete (mLog);
    if (EFI_ERROR (mRoot->Open (mRoot, &mLog, L"\\VSER.TXT", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) mLog = NULL;
  }
  Log ("start, firmware %s 0x%x", gST->FirmwareVendor, gST->FirmwareRevision);
  LoadDriver (Image, mRoot == NULL ? NULL : Loaded->DeviceHandle, L"\\Virtio10.efi");
  LoadDriver (Image, mRoot == NULL ? NULL : Loaded->DeviceHandle, L"\\VirtioSerialDxe.efi");
  ConnectAll ();
  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gVirtioDeviceProtocolGuid, NULL, &N, &H))) {
    for (I = 0; I < N; I++) {
      if (EFI_ERROR (gBS->HandleProtocol (H[I], &gVirtioDeviceProtocolGuid, (VOID **)&V)) || (V->SubSystemDeviceId != 3)) continue;
      Found++; Features = 0; V->GetDeviceFeatures (V, &Features);
      Log ("console %s rev %x features 0x%lx", ConvertDevicePathToText (DevicePathFromHandle (H[I]), FALSE, FALSE), V->Revision, Features);
      for (R = 0; R < ROUNDS; R++) {
        if (Round (H[I], R) == 0) Log ("round %d: no serial port", R);
        Status = gBS->DisconnectController (H[I], NULL, NULL);
        if (EFI_ERROR (Status)) Log ("stop driver: %r", Status);
        Status = gBS->ConnectController (H[I], NULL, NULL, FALSE);
        if (EFI_ERROR (Status)) Log ("start driver: %r", Status);
      }
    }
  }
  Log ("done, %d console device(s)", Found);
  if (mLog != NULL) { mLog->Close (mLog); mRoot->Close (mRoot); }
  gBS->Stall (500000);
  gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
  return EFI_SUCCESS;
}
