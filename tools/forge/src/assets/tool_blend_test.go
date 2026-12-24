package assets

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// Keeps the tests from finding this machine's Blender, which is only looked for
// once.
func TestMain(m *testing.M) {
	os.Setenv(blenderEnv, "/missing/blender")
	os.Exit(m.Run())
}

func write(t *testing.T, path, contents string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(contents), 0644); err != nil {
		t.Fatal(err)
	}
}

// makeGLB builds a .glb with a JSON chunk and a binary one.
func makeGLB(document string) []byte {
	for len(document)%4 != 0 {
		document += " "
	}
	bin := "\x04\x00\x00\x00BIN\x00\x01\x02\x03\x04"

	glb := []byte("glTF\x02\x00\x00\x00")
	glb = binary.LittleEndian.AppendUint32(glb, uint32(glbJSONOffset+len(document)+len(bin)))
	glb = binary.LittleEndian.AppendUint32(glb, uint32(len(document)))
	return append(glb, "JSON"+document+bin...)
}

func TestStampRoundTrip(t *testing.T) {
	glb := makeGLB(`{"asset":{"version":"2.0"},"materials":[{"extras":{"shader_parameter_charred":0.0}}]}`)
	if _, err := readStamp(glb); err == nil {
		t.Error("a .glb Forge didn't compile must not have a stamp")
	}

	want := blendStamp{Sources: "abc", Dependencies: []string{"../a.png"}}
	stamped, err := writeStamp(glb, want)
	if err != nil {
		t.Fatal(err)
	}

	got, err := readStamp(stamped)
	if err != nil || got.Sources != want.Sources || len(got.Dependencies) != 1 || got.Dependencies[0] != "../a.png" {
		t.Errorf("read back %+v, %v", got, err)
	}
	if length := binary.LittleEndian.Uint32(stamped[8:]); int(length) != len(stamped) || length%4 != 0 {
		t.Errorf("the header says %d bytes, but there are %d", length, len(stamped))
	}

	_, before, _ := splitGLB(glb)
	jsonChunk, after, err := splitGLB(stamped)
	if err != nil || !bytes.Equal(before, after) {
		t.Error("the binary chunk changed")
	}
	// The engine only takes shader parameters which are written as a real.
	if !json.Valid(jsonChunk) || !strings.Contains(string(jsonChunk), `"shader_parameter_charred":0.0`) {
		t.Errorf("the JSON was reformatted: %s", jsonChunk)
	}

	if _, err := readStamp(glb[:30]); err == nil {
		t.Error("a truncated .glb must be an error")
	}
}

// fakeTool stands in for the blend tool: its output depends on the file its
// source names, and it can be made unavailable.
type fakeTool struct {
	blendTool
	compiles    int
	unavailable bool
}

func (f *fakeTool) Name() string { return "fake" }

func (f *fakeTool) Fingerprint(d *Descriptor) (string, error) {
	if f.unavailable {
		return "", ErrUnavailable
	}
	return "fake", nil
}

func (f *fakeTool) Compile(job *Job) error {
	f.compiles++
	source, err := os.ReadFile(job.SourcePath)
	if err != nil {
		return err
	}
	job.Dependencies = []string{string(source)}

	hash, err := hashSources(job.Descriptor, job.Dependencies)
	if err != nil {
		return err
	}
	glb, err := writeStamp(makeGLB(`{"asset":{}}`), blendStamp{Sources: hash, Dependencies: job.Dependencies})
	if err != nil {
		return err
	}
	return os.WriteFile(job.OutputPath, glb, 0644)
}

func TestDependenciesAndMissingProgram(t *testing.T) {
	fake := &fakeTool{}
	Register(fake, ".fake")

	root := t.TempDir()
	assetsDir := filepath.Join(root, "assets")
	source := filepath.Join(assetsDir, "models", "ship.fake")
	texture := filepath.Join(assetsDir, "textures", "a.png")
	output := filepath.Join(root, "core", "models", "ship.glb")
	write(t, filepath.Join(assetsDir, "ship.asset.json"), `{"source": "models/ship.fake"}`)
	write(t, source, "../textures/a.png")
	write(t, texture, "one")
	write(t, filepath.Join(assetsDir, "textures", "b.png"), "b")

	options := Options{
		ProjectRoot: root,
		Roots:       []Root{{Dir: assetsDir}},
		DataCoreDir: filepath.Join(root, "core"),
		CacheDir:    filepath.Join(root, "cache"),
		Jobs:        1,
	}
	run := func(step string, wantCompiles int, wantOK bool) {
		t.Helper()
		fake.compiles = 0
		_, err := Compile(options)
		if (err == nil) != wantOK {
			t.Errorf("%s: got error %v", step, err)
		}
		if fake.compiles != wantCompiles {
			t.Errorf("%s: compiled %d times instead of %d", step, fake.compiles, wantCompiles)
		}
	}

	run("first run", 1, true)
	run("no change", 0, true)
	write(t, texture, "two")
	run("dependency changed", 1, true)
	write(t, texture, "one")
	run("dependency changed back", 0, true)
	write(t, source, "../textures/b.png")
	run("source uses another dependency", 1, true)
	write(t, texture, "three")
	run("former dependency changed", 0, true)

	fake.unavailable = true
	run("unavailable, output current", 0, true)
	if err := os.RemoveAll(options.CacheDir); err != nil {
		t.Fatal(err)
	}
	run("unavailable, no cache", 0, true)
	write(t, filepath.Join(assetsDir, "textures", "b.png"), "changed")
	run("unavailable, output stale", 0, false)
	if err := os.Remove(output); err != nil {
		t.Fatal(err)
	}
	run("unavailable, no output", 0, false)

	fake.unavailable = false
	run("available again", 1, true)
}

func TestBlendErrorsAreUnavailable(t *testing.T) {
	if _, err := findBlender(); !errors.Is(err, ErrUnavailable) {
		t.Errorf("got %v", err)
	}
}
