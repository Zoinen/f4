package sysinfo

import "testing"

func TestDarwinVolumeDrivesExposeMountedDisksForEject(t *testing.T) {
	drives := appendMountDrives(nil, []MountEntry{
		{Device: "/dev/disk4s1", MountPoint: "/Volumes/USB disk"},
	})
	if len(drives) != 1 || drives[0].InfoPath != "/Volumes/USB disk" ||
		drives[0].Name != "USB disk (/dev/disk4s1)" || drives[0].Icon != DriveMenuIconLocal ||
		drives[0].UnmountDevice != "" || drives[0].Factory == nil {
		t.Fatalf("mounted disk rows = %+v", drives)
	}
}

func TestDarwinPlatformDrivesListEachMountOnce(t *testing.T) {
	seen := make(map[string]bool)
	for _, drive := range GetPlatformDrives() {
		if drive.InfoPath == "" {
			continue
		}
		if seen[drive.InfoPath] {
			t.Errorf("duplicate mount %q", drive.InfoPath)
		}
		seen[drive.InfoPath] = true
	}
}
