package assets

import (
	"os"
	"path/filepath"
	"testing"
)

func write(t *testing.T, path, contents string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(contents), 0644); err != nil {
		t.Fatal(err)
	}
}

// fakeTool stands in for the blend tool: its output depends on the file its
// source names.
type fakeTool struct {
	copyTool
	compiles int
}

func (f *fakeTool) Name() string { return "fake" }

func (f *fakeTool) Compile(job *Job) error {
	f.compiles++
	source, err := os.ReadFile(job.SourcePath)
	if err != nil {
		return err
	}
	job.Dependencies = []string{string(source)}

	return CopyFile(filepath.Join(filepath.Dir(job.SourcePath), string(source)), job.OutputPath)
}

func TestDependencies(t *testing.T) {
	fake := &fakeTool{}
	Register(fake, ".fake")

	root := t.TempDir()
	assetsDir := filepath.Join(root, "assets")
	source := filepath.Join(assetsDir, "models", "ship.fake")
	texture := filepath.Join(assetsDir, "textures", "a.png")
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
	run := func(step string, wantCompiles int, wantOutput string) {
		t.Helper()
		fake.compiles = 0
		if _, err := Compile(options); err != nil {
			t.Fatalf("%s: %v", step, err)
		}
		if fake.compiles != wantCompiles {
			t.Errorf("%s: compiled %d times instead of %d", step, fake.compiles, wantCompiles)
		}
		output, err := os.ReadFile(filepath.Join(options.DataCoreDir, "models", "ship.fake"))
		if err != nil || string(output) != wantOutput {
			t.Errorf("%s: output is %q, %v", step, output, err)
		}
	}

	run("first run", 1, "one")
	run("no change", 0, "one")
	write(t, texture, "two")
	run("dependency changed", 1, "two")
	write(t, texture, "one")
	run("dependency changed back", 0, "one")
	write(t, source, "../textures/b.png")
	run("source uses another dependency", 1, "b")
	write(t, texture, "three")
	run("former dependency changed", 0, "b")
}
