package assets

import (
	_ "embed"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"sync"

	"github.com/zeebo/xxh3"

	"wings_of_steel/forge/paths"
)

func init() {
	Register(&blendTool{}, ".blend")
}

//go:embed export_blend.py
var exportBlendScript string

// blenderEnv names the Blender to use, for when the one Forge finds is not the
// right one.
const blenderEnv = "FORGE_BLENDER"

// The oldest Blender Forge accepts, which is the oldest the export has been
// tested with. There is no upper limit: a release that changes the exporter's
// options fails the export rather than changing its result.
const (
	minBlenderMajor = 5
	minBlenderMinor = 2
)

// blenderSlots limits how many Blenders run at once, whatever --jobs is, as
// each one needs at least 400 MB.
var blenderSlots = make(chan struct{}, 8)

// blendTool exports a .blend to the .glb the engine loads, using the Blender
// installed on this machine.
type blendTool struct{}

func (t *blendTool) Name() string {
	return "blend"
}

func (t *blendTool) OutputExtension(srcExt string) string {
	return ".glb"
}

func (t *blendTool) Fingerprint(d *Descriptor) (string, error) {
	// It takes no options, so anything here is a mistake.
	if err := d.DecodeOptions(&struct{}{}); err != nil {
		return "", err
	}

	blender, err := findBlender()
	if err != nil {
		return "", err
	}

	return fmt.Sprintf("blend/1 blender=%s script=%016x", blender.Version, xxh3.HashString(exportBlendScript)), nil
}

func (t *blendTool) Compile(job *Job) error {
	blender, err := findBlender()
	if err != nil {
		return err
	}

	blenderSlots <- struct{}{}
	defer func() { <-blenderSlots }()

	work, err := os.MkdirTemp(filepath.Dir(job.OutputPath), "blend-")
	if err != nil {
		return fmt.Errorf("failed to create a working directory: %w", err)
	}
	defer os.RemoveAll(work)

	// The exporter insists on the extension, which job.OutputPath lacks.
	output := filepath.Join(work, "out.glb")
	dependenciesPath := filepath.Join(work, "dependencies.json")
	script := filepath.Join(work, "export_blend.py")
	if err := os.WriteFile(script, []byte(exportBlendScript), 0644); err != nil {
		return fmt.Errorf("failed to write the export script: %w", err)
	}

	command := exec.Command(blender.Path,
		"--background", "--factory-startup", "--disable-autoexec",
		// Only applies to the --python after it.
		"--python-exit-code", "1",
		"--python", script,
		"--", job.SourcePath, output, dependenciesPath)
	// --factory-startup ignores the user's preferences, but would still load
	// scripts from their Blender directory.
	command.Env = append(os.Environ(), "BLENDER_USER_RESOURCES="+work)
	log, runErr := command.CombinedOutput()

	data, err := os.ReadFile(dependenciesPath)
	if runErr != nil || err != nil {
		if runErr == nil {
			runErr = errors.New("it exited without finishing the export")
		}
		return fmt.Errorf("blender failed: %w\n%s", runErr, strings.TrimSpace(string(log)))
	}
	if err := json.Unmarshal(data, &job.Dependencies); err != nil {
		return fmt.Errorf("failed to read the dependencies blender reported: %w", err)
	}

	return moveFile(output, job.OutputPath)
}

// blenderInstall is a Blender executable and its version. The size and time
// are what tell Forge that the executable changed, so that it only has to run
// Blender for its version once.
type blenderInstall struct {
	Path     string `json:"path"`
	Size     int64  `json:"size"`
	Modified int64  `json:"modified"`
	Version  string `json:"version"`
}

// findBlender returns the Blender to export with.
var findBlender = sync.OnceValues(locateBlender)

func locateBlender() (blenderInstall, error) {
	var install blenderInstall

	path := os.Getenv(blenderEnv)
	if path == "" {
		path = searchBlender()
	}
	if path == "" {
		return install, fmt.Errorf("Blender was not found. Install Blender %d.%d or newer, or set %s to its executable",
			minBlenderMajor, minBlenderMinor, blenderEnv)
	}

	// Stat follows links, so this is the real executable's size and time.
	info, err := os.Stat(path)
	if err != nil {
		return install, fmt.Errorf("Blender cannot be used: %w", err)
	}
	install = blenderInstall{Path: path, Size: info.Size(), Modified: info.ModTime().UnixNano()}

	cacheDir, err := paths.CacheDir()
	if err != nil {
		return install, err
	}
	recordPath := filepath.Join(cacheDir, "blender.json")

	var recorded blenderInstall
	if data, err := os.ReadFile(recordPath); err == nil && json.Unmarshal(data, &recorded) == nil {
		install.Version = recorded.Version
	}

	if install.Version == "" || recorded != install {
		output, err := exec.Command(path, "--version").CombinedOutput()
		if err != nil {
			return install, fmt.Errorf("failed to query the version of %s: %w\n%s", path, err, output)
		}

		match := regexp.MustCompile(`(?m)^Blender (\d+\.\d+\S*)`).FindSubmatch(output)
		if match == nil {
			return install, fmt.Errorf("%s does not report a Blender version", path)
		}
		install.Version = string(match[1])

		data, err := json.Marshal(install)
		if err != nil {
			return install, err
		}
		if err := writeFileAtomic(recordPath, data); err != nil {
			return install, err
		}
	}

	if major, minor := parseVersion(install.Version); major < minBlenderMajor || (major == minBlenderMajor && minor < minBlenderMinor) {
		return install, fmt.Errorf("%s is Blender %s, but %d.%d or newer is needed", path, install.Version, minBlenderMajor, minBlenderMinor)
	}

	return install, nil
}

// searchBlender looks for Blender on the PATH, then where its Windows and macOS
// installers put it, as they do not add it to the PATH.
func searchBlender() string {
	if path, err := exec.LookPath("blender"); err == nil {
		return path
	}

	var pattern string
	switch runtime.GOOS {
	case "windows":
		pattern = filepath.Join(os.Getenv("ProgramFiles"), "Blender Foundation", "Blender *", "blender.exe")
	case "darwin":
		pattern = "/Applications/Blender*.app/Contents/MacOS/Blender"
	}

	// The newest version wins.
	var newest string
	var newestMajor, newestMinor int
	matches, _ := filepath.Glob(pattern)
	for _, match := range matches {
		major, minor := parseVersion(match)
		if newest == "" || major > newestMajor || (major == newestMajor && minor > newestMinor) {
			newest, newestMajor, newestMinor = match, major, minor
		}
	}

	return newest
}

var versionPattern = regexp.MustCompile(`(\d+)\.(\d+)`)

// parseVersion returns the first "major.minor" in the text, or zeros.
func parseVersion(text string) (major, minor int) {
	if match := versionPattern.FindStringSubmatch(text); match != nil {
		major, _ = strconv.Atoi(match[1])
		minor, _ = strconv.Atoi(match[2])
	}

	return major, minor
}
