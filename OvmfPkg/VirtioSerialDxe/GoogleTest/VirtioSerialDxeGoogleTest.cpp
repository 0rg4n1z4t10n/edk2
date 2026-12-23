/** @file
  Host-based tests for VirtioSerialDxe, run against a model of a virtio console
  device that only accepts virtqueues that are set up before DRIVER_OK.

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Library/GoogleTestLib.h>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

extern "C" {
  #include <Uefi.h>
  #include <IndustryStandard/VirtioSerial.h>
  #include <Library/BaseLib.h>
  #include <Library/BaseMemoryLib.h>
  #include <Library/DevicePathLib.h>
  #include <Library/MemoryAllocationLib.h>
  #include <Library/UefiBootServicesTableLib.h>
  #include <Library/VirtioLib.h>
  #include <Protocol/DevicePath.h>
  #include <Protocol/DriverBinding.h>
  #include <Protocol/SerialIo.h>
  #include <Protocol/VirtioDevice.h>
  #include "../VirtioSerial.h"

  EFI_STATUS
  EFIAPI
  VirtioSerialEntryPoint (
    IN EFI_HANDLE        ImageHandle,
    IN EFI_SYSTEM_TABLE  *SystemTable
    );
}

#define QUEUE_SIZE         16
#define QUEUE_SETUP_STEPS  7
#define CONTROL_STEPS      (1 + 2 * QUEUE_SETUP_STEPS)
#define PORT_STEPS         (2 * QUEUE_SETUP_STEPS)

struct QUEUE {
  VRING      Ring;
  BOOLEAN    Enabled;
  BOOLEAN    Freed;
  BOOLEAN    Notified;
  UINT16     LastAvail;
};

struct VIRTIO_CONSOLE {
  VIRTIO_DEVICE_PROTOCOL           VirtIo;
  UINT64                           Features;
  UINT64                           GuestFeatures;
  UINT32                           MaxPorts;
  std::vector<UINT32>              Ports;
  std::set<UINT32>                 OtherPorts;
  std::vector<QUEUE>               Queues;
  UINT8                            Status;
  UINT16                           QueueSel;
  std::map<UINT32, std::string>    Output;
  std::map<UINT32, UINT16>         PortReady;
  std::map<UINT32, UINTN>          TimesOpened;
  std::map<VOID *, UINTN>          SharedPages;
  UINTN                            Mappings;
  UINTN                            FailStep;
  BOOLEAN                          NotifiedEarly;
  BOOLEAN                          FreedLiveQueue;
  BOOLEAN                          OverfilledQueue;
};

struct PROTOCOL_ENTRY {
  EFI_HANDLE    Handle;
  EFI_GUID      Guid;
  VOID          *Interface;
};

static VIRTIO_CONSOLE               mDevice;
static EFI_BOOT_SERVICES            mBootServices;
static std::vector<PROTOCOL_ENTRY>  mProtocols;
static UINTN                        mLastHandle;
static EFI_EVENT_NOTIFY             mTimerNotify;
static VOID                         *mTimerContext;

static
UINT16
RxQueue (
  UINT32  Port
  )
{
  return (UINT16)(Port == 0 ? VIRTIO_SERIAL_Q_RX_PORT0 : VIRTIO_SERIAL_Q_RX_BASE + (Port - 1) * 2);
}

static
VRING_DESC
PopBuffer (
  QUEUE  &Queue
  )
{
  UINT16      Slot = Queue.LastAvail % QUEUE_SIZE;
  UINT16      Id   = Queue.Ring.Avail.Ring[Slot];
  VRING_DESC  Desc;

  CopyMem (&Desc, (VOID *)&Queue.Ring.Desc[Id], sizeof (Desc));

  Queue.Ring.Used.UsedElem[Slot].Id  = Id;
  Queue.Ring.Used.UsedElem[Slot].Len = 0;
  Queue.LastAvail++;
  return Desc;
}

static
BOOLEAN
HasBuffer (
  QUEUE  &Queue
  )
{
  if (!Queue.Enabled || (*Queue.Ring.Avail.Idx == Queue.LastAvail)) {
    return FALSE;
  }

  if ((UINT16)(*Queue.Ring.Avail.Idx - Queue.LastAvail) > QUEUE_SIZE) {
    mDevice.OverfilledQueue = TRUE;
    return FALSE;
  }

  return TRUE;
}

static
BOOLEAN
FailsNow (
  )
{
  return (mDevice.FailStep != 0) && (--mDevice.FailStep == 0);
}

static
VOID
CheckFreedQueues (
  )
{
  if ((mDevice.Status & VSTAT_DRIVER_OK) == 0) {
    return;
  }

  for (QUEUE &Queue : mDevice.Queues) {
    if (Queue.Freed) {
      mDevice.FreedLiveQueue = TRUE;
      Queue                  = { };
    }
  }
}

static
BOOLEAN
SendToDriver (
  UINT16             Index,
  const std::string  &Data
  )
{
  QUEUE       &Queue = mDevice.Queues[Index];
  UINT16      Slot;
  VRING_DESC  Desc;

  if (!Queue.Notified || !HasBuffer (Queue)) {
    Queue.Notified = FALSE;
    return FALSE;
  }

  Slot = Queue.LastAvail % QUEUE_SIZE;
  Desc = PopBuffer (Queue);
  EXPECT_NE (Desc.Flags & VRING_DESC_F_WRITE, 0);
  if (Desc.Len < Data.size ()) {
    ADD_FAILURE () << "receive buffer holds only " << Desc.Len << " bytes";
    return FALSE;
  }

  CopyMem ((VOID *)(UINTN)Desc.Addr, Data.data (), Data.size ());
  Queue.Ring.Used.UsedElem[Slot].Len = (UINT32)Data.size ();
  *Queue.Ring.Used.Idx               = Queue.LastAvail;
  return TRUE;
}

static
VOID
SendControl (
  UINT32  Port,
  UINT16  Event,
  UINT16  Value = 1
  )
{
  VIRTIO_SERIAL_CONTROL  Control = { Port, Event, Value };

  SendToDriver (VIRTIO_SERIAL_Q_RX_CTRL, std::string ((CHAR8 *)&Control, sizeof (Control)));
}

static
VOID
HandleControl (
  const std::string  &Data
  )
{
  VIRTIO_SERIAL_CONTROL  Control;

  CopyMem (&Control, Data.data (), sizeof (Control));
  switch (Control.Event) {
    case VIRTIO_SERIAL_DEVICE_READY:
      for (UINT32 Port : mDevice.Ports) {
        SendControl (Port, VIRTIO_SERIAL_DEVICE_ADD);
      }

      break;
    case VIRTIO_SERIAL_PORT_READY:
      mDevice.PortReady[Control.Id]   = Control.Value;
      mDevice.TimesOpened[Control.Id] = 0;
      if (Control.Value == 1) {
        if (mDevice.OtherPorts.count (Control.Id) == 0) {
          SendControl (Control.Id, VIRTIO_SERIAL_CONSOLE_PORT);
        }

        SendControl (Control.Id, VIRTIO_SERIAL_PORT_OPEN);
      }

      break;
    case VIRTIO_SERIAL_PORT_OPEN:
      EXPECT_EQ (Control.Value, 1);
      mDevice.TimesOpened[Control.Id]++;
      break;
  }
}

extern "C" {
  static
  EFI_STATUS
  EFIAPI
  GetDeviceFeatures (
    IN  VIRTIO_DEVICE_PROTOCOL  *This,
    OUT UINT64                  *DeviceFeatures
    )
  {
    *DeviceFeatures = mDevice.Features;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetGuestFeatures (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT64                  Features
    )
  {
    mDevice.GuestFeatures = Features;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetQueueAddress (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN VRING                   *Ring,
    IN UINT64                  RingBaseShift
    )
  {
    if (FailsNow ()) {
      return EFI_DEVICE_ERROR;
    }

    if ((mDevice.Status & VSTAT_DRIVER_OK) == 0) {
      mDevice.Queues[mDevice.QueueSel] = { *Ring, TRUE, FALSE, FALSE, 0 };
    }

    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetQueueSel (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT16                  Index
    )
  {
    mDevice.QueueSel = Index;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetQueueNotify (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT16                  Index
    )
  {
    if ((mDevice.Status & VSTAT_DRIVER_OK) == 0) {
      mDevice.NotifiedEarly = TRUE;
    }

    mDevice.Queues[Index].Notified = TRUE;
    if (Index % 2 == 0) {
      return EFI_SUCCESS;
    }

    while (HasBuffer (mDevice.Queues[Index])) {
      VRING_DESC   Desc = PopBuffer (mDevice.Queues[Index]);
      std::string  Data ((CHAR8 *)(UINTN)Desc.Addr, Desc.Len);

      EXPECT_EQ (Desc.Flags & VRING_DESC_F_WRITE, 0);
      *mDevice.Queues[Index].Ring.Used.Idx = mDevice.Queues[Index].LastAvail;
      if (Index == VIRTIO_SERIAL_Q_TX_CTRL) {
        HandleControl (Data);
      } else {
        mDevice.Output[Index == VIRTIO_SERIAL_Q_TX_PORT0 ? 0 : (Index - VIRTIO_SERIAL_Q_TX_BASE) / 2 + 1] += Data;
      }
    }

    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetQueueAlign (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT32                  Alignment
    )
  {
    return FailsNow () ? EFI_DEVICE_ERROR : EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetPageSize (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT32                  PageSize
    )
  {
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  GetQueueNumMax (
    IN  VIRTIO_DEVICE_PROTOCOL  *This,
    OUT UINT16                  *QueueNumMax
    )
  {
    *QueueNumMax = (mDevice.QueueSel < mDevice.Queues.size ()) ? QUEUE_SIZE : 0;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetQueueNum (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT16                  QueueSize
    )
  {
    EXPECT_EQ (QueueSize, QUEUE_SIZE);
    return FailsNow () ? EFI_DEVICE_ERROR : EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  GetDeviceStatus (
    IN  VIRTIO_DEVICE_PROTOCOL  *This,
    OUT UINT8                   *DeviceStatus
    )
  {
    *DeviceStatus = mDevice.Status;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetDeviceStatus (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINT8                   DeviceStatus
    )
  {
    mDevice.Status = DeviceStatus;
    if (DeviceStatus == 0) {
      std::fill (mDevice.Queues.begin (), mDevice.Queues.end (), QUEUE { });
    }

    CheckFreedQueues ();

    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  ReadDevice (
    IN  VIRTIO_DEVICE_PROTOCOL  *This,
    IN  UINTN                   FieldOffset,
    IN  UINTN                   FieldSize,
    IN  UINTN                   BufferSize,
    OUT VOID                    *Buffer
    )
  {
    if (FieldOffset != OFFSET_OF (VIRTIO_SERIAL_CONFIG, MaxPorts)) {
      return EFI_UNSUPPORTED;
    }

    if (FailsNow ()) {
      return EFI_DEVICE_ERROR;
    }

    CopyMem (Buffer, &mDevice.MaxPorts, BufferSize);
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  AllocateSharedPages (
    IN     VIRTIO_DEVICE_PROTOCOL  *This,
    IN     UINTN                   Pages,
    IN OUT VOID                    **HostAddress
    )
  {
    if (FailsNow ()) {
      return EFI_DEVICE_ERROR;
    }

    *HostAddress                      = AllocatePages (Pages);
    mDevice.SharedPages[*HostAddress] = Pages;
    return EFI_SUCCESS;
  }

  static
  VOID
  EFIAPI
  FreeSharedPages (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN UINTN                   Pages,
    IN VOID                    *HostAddress
    )
  {
    for (QUEUE &Queue : mDevice.Queues) {
      if (Queue.Enabled && (Queue.Ring.Base == HostAddress)) {
        Queue.Freed = TRUE;
      }
    }

    CheckFreedQueues ();
    mDevice.SharedPages.erase (HostAddress);
    FreePages (HostAddress, Pages);
  }

  static
  EFI_STATUS
  EFIAPI
  MapSharedBuffer (
    IN     VIRTIO_DEVICE_PROTOCOL  *This,
    IN     VIRTIO_MAP_OPERATION    Operation,
    IN     VOID                    *HostAddress,
    IN OUT UINTN                   *NumberOfBytes,
    OUT    EFI_PHYSICAL_ADDRESS    *DeviceAddress,
    OUT    VOID                    **Mapping
    )
  {
    if (FailsNow ()) {
      return EFI_DEVICE_ERROR;
    }

    mDevice.Mappings++;
    *DeviceAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)HostAddress;
    *Mapping       = HostAddress;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  UnmapSharedBuffer (
    IN VIRTIO_DEVICE_PROTOCOL  *This,
    IN VOID                    *Mapping
    )
  {
    mDevice.Mappings--;
    return EFI_SUCCESS;
  }

  static
  EFI_TPL
  EFIAPI
  RaiseTpl (
    IN EFI_TPL  NewTpl
    )
  {
    return TPL_APPLICATION;
  }

  static
  VOID
  EFIAPI
  RestoreTpl (
    IN EFI_TPL  OldTpl
    )
  {
  }

  static
  EFI_STATUS
  EFIAPI
  Stall (
    IN UINTN  Microseconds
    )
  {
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  CreateEvent (
    IN  UINT32            Type,
    IN  EFI_TPL           NotifyTpl,
    IN  EFI_EVENT_NOTIFY  NotifyFunction,
    IN  VOID              *NotifyContext,
    OUT EFI_EVENT         *Event
    )
  {
    if ((Type & EVT_TIMER) != 0) {
      mTimerNotify  = NotifyFunction;
      mTimerContext = NotifyContext;
    }

    *Event = (EFI_EVENT)(UINTN)NotifyFunction;
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  SetTimer (
    IN EFI_EVENT        Event,
    IN EFI_TIMER_DELAY  Type,
    IN UINT64           TriggerTime
    )
  {
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  CloseEvent (
    IN EFI_EVENT  Event
    )
  {
    if (Event == NULL) {
      return EFI_INVALID_PARAMETER;
    }

    if (Event == (EFI_EVENT)(UINTN)mTimerNotify) {
      mTimerNotify = NULL;
    }

    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  OpenProtocol (
    IN  EFI_HANDLE  Handle,
    IN  EFI_GUID    *Protocol,
    OUT VOID        **Interface OPTIONAL,
    IN  EFI_HANDLE  AgentHandle,
    IN  EFI_HANDLE  ControllerHandle,
    IN  UINT32      Attributes
    )
  {
    for (PROTOCOL_ENTRY &Entry : mProtocols) {
      if ((Entry.Handle == Handle) && CompareGuid (&Entry.Guid, Protocol)) {
        *Interface = Entry.Interface;
        return EFI_SUCCESS;
      }
    }

    return EFI_UNSUPPORTED;
  }

  static
  EFI_STATUS
  EFIAPI
  CloseProtocol (
    IN EFI_HANDLE  Handle,
    IN EFI_GUID    *Protocol,
    IN EFI_HANDLE  AgentHandle,
    IN EFI_HANDLE  ControllerHandle
    )
  {
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  InstallMultipleProtocolInterfaces (
    IN OUT EFI_HANDLE  *Handle,
    ...
    )
  {
    VA_LIST   Args;
    EFI_GUID  *Guid;

    if (*Handle == NULL) {
      mLastHandle++;
      *Handle = (EFI_HANDLE)mLastHandle;
    }

    VA_START (Args, Handle);
    for (Guid = VA_ARG (Args, EFI_GUID *); Guid != NULL; Guid = VA_ARG (Args, EFI_GUID *)) {
      mProtocols.push_back ({ *Handle, *Guid, VA_ARG (Args, VOID *) });
    }

    VA_END (Args);
    return EFI_SUCCESS;
  }

  static
  EFI_STATUS
  EFIAPI
  UninstallMultipleProtocolInterfaces (
    IN EFI_HANDLE  Handle,
    ...
    )
  {
    for (auto Entry = mProtocols.begin (); Entry != mProtocols.end ();) {
      if (Entry->Handle == Handle) {
        Entry = mProtocols.erase (Entry);
      } else {
        Entry++;
      }
    }

    return EFI_SUCCESS;
  }
}

class VirtioSerialDxeTest : public testing::Test {
protected:
  EFI_BOOT_SERVICES *SavedBootServices;
  EFI_DRIVER_BINDING_PROTOCOL *Binding;
  EFI_DEVICE_PATH_PROTOCOL DevicePath;
  EFI_HANDLE Controller;

  void
  SetUp (
    ) override
  {
    mBootServices                                     = { };
    mBootServices.RaiseTPL                            = RaiseTpl;
    mBootServices.RestoreTPL                          = RestoreTpl;
    mBootServices.Stall                               = Stall;
    mBootServices.CreateEvent                         = CreateEvent;
    mBootServices.SetTimer                            = SetTimer;
    mBootServices.CloseEvent                          = CloseEvent;
    mBootServices.OpenProtocol                        = OpenProtocol;
    mBootServices.CloseProtocol                       = CloseProtocol;
    mBootServices.InstallMultipleProtocolInterfaces   = InstallMultipleProtocolInterfaces;
    mBootServices.UninstallMultipleProtocolInterfaces = UninstallMultipleProtocolInterfaces;

    SavedBootServices = gBS;
    gBS               = &mBootServices;
    mTimerNotify      = NULL;
    mProtocols.clear ();

    mDevice                            = { };
    mDevice.VirtIo.Revision            = VIRTIO_SPEC_REVISION (1, 0, 0);
    mDevice.VirtIo.SubSystemDeviceId   = VIRTIO_SUBSYSTEM_CONSOLE;
    mDevice.VirtIo.GetDeviceFeatures   = GetDeviceFeatures;
    mDevice.VirtIo.SetGuestFeatures    = SetGuestFeatures;
    mDevice.VirtIo.SetQueueAddress     = SetQueueAddress;
    mDevice.VirtIo.SetQueueSel         = SetQueueSel;
    mDevice.VirtIo.SetQueueNotify      = SetQueueNotify;
    mDevice.VirtIo.SetQueueAlign       = SetQueueAlign;
    mDevice.VirtIo.SetPageSize         = SetPageSize;
    mDevice.VirtIo.GetQueueNumMax      = GetQueueNumMax;
    mDevice.VirtIo.SetQueueNum         = SetQueueNum;
    mDevice.VirtIo.GetDeviceStatus     = GetDeviceStatus;
    mDevice.VirtIo.SetDeviceStatus     = SetDeviceStatus;
    mDevice.VirtIo.ReadDevice          = ReadDevice;
    mDevice.VirtIo.AllocateSharedPages = AllocateSharedPages;
    mDevice.VirtIo.FreeSharedPages     = FreeSharedPages;
    mDevice.VirtIo.MapSharedBuffer     = MapSharedBuffer;
    mDevice.VirtIo.UnmapSharedBuffer   = UnmapSharedBuffer;

    SetDevicePathEndNode (&DevicePath);
    Controller = NULL;
    InstallMultipleProtocolInterfaces (
      &Controller,
      &gVirtioDeviceProtocolGuid,
      &mDevice.VirtIo,
      &gEfiDevicePathProtocolGuid,
      &DevicePath,
      NULL
      );

    mLastHandle++;
    ASSERT_EQ (VirtioSerialEntryPoint ((EFI_HANDLE)mLastHandle, NULL), EFI_SUCCESS);
    Binding = NULL;
    for (PROTOCOL_ENTRY &Entry : mProtocols) {
      if (CompareGuid (&Entry.Guid, &gEfiDriverBindingProtocolGuid)) {
        Binding = (EFI_DRIVER_BINDING_PROTOCOL *)Entry.Interface;
      }
    }

    ASSERT_NE (Binding, nullptr);
  }

  void
  TearDown (
    ) override
  {
    EXPECT_FALSE (mDevice.NotifiedEarly);
    EXPECT_FALSE (mDevice.FreedLiveQueue);
    EXPECT_FALSE (mDevice.OverfilledQueue);
    gBS = SavedBootServices;
  }

  EFI_STATUS
  Start (
    UINT64  Features,
    UINTN   QueueCount
    )
  {
    EFI_STATUS  Status;

    mDevice.Features = VIRTIO_F_VERSION_1 | Features;
    mDevice.Queues.resize (QueueCount);
    Status = Binding->Start (Binding, Controller, NULL);
    if (EFI_ERROR (Status)) {
      EXPECT_EQ (mDevice.Status & (VSTAT_DRIVER_OK | VSTAT_FAILED), VSTAT_FAILED);
      EXPECT_TRUE (mDevice.SharedPages.empty ());
      EXPECT_EQ (mDevice.Mappings, 0U);
    } else {
      EXPECT_EQ (mDevice.GuestFeatures, mDevice.Features);
    }

    return Status;
  }

  EFI_STATUS
  StartMultiport (
    UINT32               MaxPorts,
    std::vector<UINT32>  Ports
    )
  {
    mDevice.MaxPorts = MaxPorts;
    mDevice.Ports    = Ports;
    return Start (VIRTIO_SERIAL_F_MULTIPORT, (MaxPorts + 1) * 2);
  }

  void
  Stop (
    )
  {
    EXPECT_EQ (Binding->Stop (Binding, Controller, 0, NULL), EFI_SUCCESS);
    EXPECT_EQ (mDevice.Status, 0);
    EXPECT_TRUE (mDevice.SharedPages.empty ());
    EXPECT_EQ (mDevice.Mappings, 0U);
    EXPECT_EQ (mTimerNotify, nullptr);
  }

  void
  RunTimer (
    )
  {
    ASSERT_NE (mTimerNotify, nullptr);
    mTimerNotify (NULL, mTimerContext);
  }

  EFI_SERIAL_IO_PROTOCOL *
  SerialIo (
    UINT32  Port
    )
  {
    EFI_DEVICE_PATH_PROTOCOL  *Path;
    VOID                      *Interface;

    for (PROTOCOL_ENTRY &Entry : mProtocols) {
      if (!CompareGuid (&Entry.Guid, &gEfiSerialIoProtocolGuid)) {
        continue;
      }

      if (EFI_ERROR (OpenProtocol (Entry.Handle, &gEfiDevicePathProtocolGuid, &Interface, NULL, NULL, 0))) {
        continue;
      }

      Path = (EFI_DEVICE_PATH_PROTOCOL *)Interface;
      if (((ACPI_HID_DEVICE_PATH *)Path)->UID == Port) {
        return (EFI_SERIAL_IO_PROTOCOL *)Entry.Interface;
      }
    }

    return NULL;
  }

  std::string
  Read (
    UINT32  Port
    )
  {
    EFI_SERIAL_IO_PROTOCOL  *Serial = SerialIo (Port);
    CHAR8                   Buffer[64];
    UINTN                   Size = sizeof (Buffer);
    UINT32                  Control;

    EXPECT_EQ (Serial->GetControl (Serial, &Control), EFI_SUCCESS);
    if ((Control & EFI_SERIAL_INPUT_BUFFER_EMPTY) != 0) {
      return "";
    }

    EXPECT_EQ (Serial->Read (Serial, &Size, Buffer), EFI_SUCCESS);
    return std::string (Buffer, Size);
  }

  void
  ExpectPortWorks (
    UINT32  Port
    )
  {
    EFI_SERIAL_IO_PROTOCOL  *Serial = SerialIo (Port);
    UINT32                  Control;

    ASSERT_NE (Serial, nullptr);
    for (UINTN Index = 0; Index < 3 * QUEUE_SIZE; Index++) {
      std::string  Text = "message " + std::to_string (Index);
      UINTN        Size = Text.size ();

      mDevice.Output[Port].clear ();
      EXPECT_EQ (Serial->Write (Serial, &Size, Text.data ()), EFI_SUCCESS);
      EXPECT_EQ (Size, Text.size ());
      EXPECT_EQ (Serial->GetControl (Serial, &Control), EFI_SUCCESS);
      ASSERT_EQ (mDevice.Output[Port], Text);

      ASSERT_TRUE (SendToDriver (RxQueue (Port), Text));
      ASSERT_EQ (Read (Port), Text);
    }
  }
};

TEST_F (VirtioSerialDxeTest, MultiportConsoles) {
  ASSERT_EQ (StartMultiport (4, { 0, 3 }), EFI_SUCCESS);
  EXPECT_EQ (mDevice.TimesOpened[0], 1U);
  EXPECT_EQ (mDevice.TimesOpened[3], 1U);
  ExpectPortWorks (0);
  ExpectPortWorks (3);
  EXPECT_EQ (SerialIo (1), nullptr);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, NoMultiport) {
  ASSERT_EQ (Start (0, 2), EFI_SUCCESS);
  ExpectPortWorks (0);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, NoMultiportWithControlQueues) {
  mDevice.Ports = { 0 };
  ASSERT_EQ (Start (0, 4), EFI_SUCCESS);
  EXPECT_FALSE (mDevice.Queues[VIRTIO_SERIAL_Q_RX_CTRL].Enabled);
  EXPECT_FALSE (mDevice.Queues[VIRTIO_SERIAL_Q_TX_CTRL].Enabled);
  ExpectPortWorks (0);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, UnplugAndReplug) {
  ASSERT_EQ (StartMultiport (4, { 0, 1 }), EFI_SUCCESS);
  ExpectPortWorks (1);

  for (UINTN Round = 0; Round < 3; Round++) {
    while (SendToDriver (RxQueue (1), "unread")) {
    }

    SendControl (1, VIRTIO_SERIAL_DEVICE_REMOVE);
    RunTimer ();
    EXPECT_EQ (SerialIo (1), nullptr);
    ExpectPortWorks (0);

    SendControl (1, VIRTIO_SERIAL_PORT_OPEN);
    SendControl (1, VIRTIO_SERIAL_DEVICE_ADD);
    RunTimer ();
    EXPECT_EQ (mDevice.PortReady[1], 1);
    EXPECT_EQ (mDevice.TimesOpened[1], 1U);
    ASSERT_NE (SerialIo (1), nullptr);
    EXPECT_EQ (Read (1), "");
    ExpectPortWorks (1);
  }

  Stop ();
}

TEST_F (VirtioSerialDxeTest, HotplugNewPort) {
  ASSERT_EQ (StartMultiport (4, { 0 }), EFI_SUCCESS);
  SendControl (2, VIRTIO_SERIAL_PORT_OPEN);
  SendControl (2, VIRTIO_SERIAL_DEVICE_ADD);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[2], 1U);
  ExpectPortWorks (2);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, CloseAndReopenPort) {
  CHAR8  Text[] = "lost";
  UINTN  Size   = sizeof (Text);

  ASSERT_EQ (StartMultiport (4, { 0, 1 }), EFI_SUCCESS);
  SendControl (1, VIRTIO_SERIAL_PORT_OPEN, 0);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[1], 1U);
  ASSERT_NE (SerialIo (1), nullptr);
  EXPECT_EQ (SerialIo (1)->Write (SerialIo (1), &Size, Text), EFI_SUCCESS);
  EXPECT_EQ (Size, 0U);

  SendControl (1, VIRTIO_SERIAL_PORT_OPEN);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[1], 2U);
  ExpectPortWorks (1);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, ReplugPortThatIsNoConsole) {
  mDevice.OtherPorts = { 1 };
  ASSERT_EQ (StartMultiport (4, { 0, 1 }), EFI_SUCCESS);
  EXPECT_EQ (mDevice.TimesOpened[1], 1U);

  SendControl (1, VIRTIO_SERIAL_DEVICE_REMOVE);
  SendControl (1, VIRTIO_SERIAL_DEVICE_ADD);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[1], 1U);
  EXPECT_EQ (SerialIo (1), nullptr);
  ExpectPortWorks (0);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, AnswersConsolePortWhenOpen) {
  mDevice.OtherPorts = { 1 };
  ASSERT_EQ (StartMultiport (4, { 0, 1 }), EFI_SUCCESS);
  EXPECT_EQ (mDevice.TimesOpened[1], 1U);

  SendControl (1, VIRTIO_SERIAL_CONSOLE_PORT);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[1], 2U);
  ExpectPortWorks (1);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, IgnoresPortsThatWereNotAdded) {
  ASSERT_EQ (StartMultiport (4, { 0 }), EFI_SUCCESS);
  SendControl (2, VIRTIO_SERIAL_CONSOLE_PORT);
  SendControl (2, VIRTIO_SERIAL_PORT_OPEN);
  RunTimer ();
  EXPECT_EQ (mDevice.TimesOpened[2], 0U);
  EXPECT_EQ (SerialIo (2), nullptr);
  ExpectPortWorks (0);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, MorePortsThanSupported) {
  ASSERT_EQ (StartMultiport (31, { 0, MAX_PORTS - 1, MAX_PORTS }), EFI_SUCCESS);
  EXPECT_EQ (mDevice.PortReady[MAX_PORTS], 0);
  EXPECT_EQ (SerialIo (MAX_PORTS), nullptr);
  ExpectPortWorks (0);
  ExpectPortWorks (MAX_PORTS - 1);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, RefusesPortWithoutQueues) {
  ASSERT_EQ (StartMultiport (2, { 0, 2 }), EFI_SUCCESS);
  EXPECT_EQ (mDevice.PortReady[2], 0);
  EXPECT_EQ (SerialIo (2), nullptr);
  ExpectPortWorks (0);
  Stop ();
}

TEST_F (VirtioSerialDxeTest, ControlFailures) {
  for (UINTN Failure = 1; Failure <= CONTROL_STEPS; Failure++) {
    SCOPED_TRACE (Failure);
    mDevice.FailStep = Failure;
    EXPECT_EQ (StartMultiport (2, { 0, 1 }), EFI_DEVICE_ERROR);
  }
}

TEST_F (VirtioSerialDxeTest, PortQueueFailures) {
  for (UINTN Failure = 1; Failure <= 2 * PORT_STEPS; Failure++) {
    UINT32  BadPort = (Failure <= PORT_STEPS) ? 0 : 1;

    SCOPED_TRACE (Failure);
    mDevice.FailStep = CONTROL_STEPS + Failure;
    ASSERT_EQ (StartMultiport (2, { 0, 1 }), EFI_SUCCESS);
    EXPECT_EQ (mDevice.PortReady[BadPort], 0);
    EXPECT_EQ (SerialIo (BadPort), nullptr);
    ExpectPortWorks (1 - BadPort);
    Stop ();
  }
}

TEST_F (VirtioSerialDxeTest, NoMultiportQueueFailures) {
  for (UINTN Failure = 1; Failure <= PORT_STEPS; Failure++) {
    SCOPED_TRACE (Failure);
    mDevice.FailStep = Failure;
    EXPECT_EQ (Start (0, 2), EFI_DEVICE_ERROR);
  }
}

int
main (
  int   argc,
  char  *argv[]
  )
{
  testing::InitGoogleTest (&argc, argv);
  return RUN_ALL_TESTS ();
}
