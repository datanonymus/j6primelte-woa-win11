#include <Library/SmBiosTableLib.h>

VOID
PlatformUpdateSmBiosTables (
  IN OUT EFI_SMBIOS_TABLES *SmBiosTables
  )
{
  if (SmBiosTables != NULL && SmBiosTables->Type4 != NULL) {
    SmBiosTables->Type4->Table.ExternalClock = 19;
    SmBiosTables->Type4->Table.MaxSpeed      = 1400;
    SmBiosTables->Type4->Table.CurrentSpeed  = 1400;
  }
}

VOID
PlatformSmBiosCleanUp (
  IN OUT EFI_SMBIOS_TABLES *SmBiosTables
  )
{
  (VOID)SmBiosTables;
}
