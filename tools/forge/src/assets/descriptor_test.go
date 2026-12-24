package assets

import (
	"path/filepath"
	"reflect"
	"strings"
	"testing"
)

func TestFolderSource(t *testing.T) {
	root := t.TempDir()
	assetsDir := filepath.Join(root, "assets")
	coreDir := filepath.Join(root, "core")
	for _, name := range []string{"a.wgsl", "common/b.wgsl", "c.png", ".DS_Store", ".hidden/d.wgsl", "other.asset.json"} {
		contents := "x"
		if name == "other.asset.json" {
			contents = `{"source": "shaders/a.wgsl", "destination": "copy/a.wgsl"}`
		}
		write(t, filepath.Join(assetsDir, "shaders", filepath.FromSlash(name)), contents)
	}

	discover := func(descriptor string) ([]string, error) {
		write(t, filepath.Join(assetsDir, "shaders.asset.json"), descriptor)
		descriptors, err := Discover(root, []Root{{Dir: assetsDir}}, coreDir)
		var destinations []string
		for _, d := range descriptors {
			destinations = append(destinations, d.VFSPath())
		}
		return destinations, err
	}

	for descriptor, want := range map[string][]string{
		`{"source": "shaders"}`:                        {"/shaders/a.wgsl", "/shaders/c.ktx2", "/shaders/common/b.wgsl", "/copy/a.wgsl"},
		`{"source": "shaders/", "destination": "out"}`: {"/out/a.wgsl", "/out/c.ktx2", "/out/common/b.wgsl", "/copy/a.wgsl"},
	} {
		got, err := discover(descriptor)
		if err != nil {
			t.Fatal(err)
		}
		if !reflect.DeepEqual(got, want) {
			t.Errorf("%s: got %v, want %v", descriptor, got, want)
		}
	}

	for descriptor, want := range map[string]string{
		`{"source": "shaders", "destination": "copy"}`:            "both write to '/copy/a.wgsl'",
		`{"source": "shaders", "destination": "shaders/pandora"}`: "reserved",
		`{"source": "shaders", "destination": "../out"}`:          "must not escape",
	} {
		if _, err := discover(descriptor); err == nil || !strings.Contains(err.Error(), want) {
			t.Errorf("%s: got error %v, want one containing %q", descriptor, err, want)
		}
	}
}
