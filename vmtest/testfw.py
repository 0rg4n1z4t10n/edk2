"""Test-only: add VirtioSerialDxe to the firmware of VMMs whose upstream build lacks it. Run in an edk2 tree."""
import sys
def ed(p,*s):
    t=open(p,newline='').read().replace('\r\n','\n')
    for a,b in s:
        assert a in t,(p,a); t=t.replace(a,b,1)
    open(p,'w',newline='').write(t.replace('\n','\r\n'))
S='OvmfPkg/VirtioSerialDxe/VirtioSerial.inf\n'
ed('OvmfPkg/CloudHv/CloudHvX64.dsc',('  OvmfPkg/VirtioRngDxe/VirtioRng.inf\n','  OvmfPkg/VirtioRngDxe/VirtioRng.inf\n  '+S))
ed('OvmfPkg/CloudHv/CloudHvX64.fdf',('INF  OvmfPkg/VirtioRngDxe/VirtioRng.inf\n','INF  OvmfPkg/VirtioRngDxe/VirtioRng.inf\nINF  '+S))
for x in ('ArmVirtKvmTool','ArmVirtCloudHv'):
    ed(f'ArmVirtPkg/{x}.dsc',('  OvmfPkg/VirtioNetDxe/VirtioNet.inf\n','  OvmfPkg/VirtioNetDxe/VirtioNet.inf\n  '+S))
    ed(f'ArmVirtPkg/{x}.fdf',('  INF OvmfPkg/VirtioNetDxe/VirtioNet.inf\n','  INF OvmfPkg/VirtioNetDxe/VirtioNet.inf\n  INF '+S))
