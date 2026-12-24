package assets

import (
	"bytes"
	_ "embed"
	"encoding/binary"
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
//
// Its output is meant to be committed, so that machines without Blender can
// build. Every .glb is stamped with a hash of the files it was compiled from,
// which is how such a machine knows that the committed one is current.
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

	sourcesHash, err := hashSources(job.Descriptor, job.Dependencies)
	if err != nil {
		return err
	}

	glb, err := os.ReadFile(output)
	if err != nil {
		return fmt.Errorf("failed to read the exported model: %w", err)
	}
	glb, err = writeStamp(glb, blendStamp{Sources: sourcesHash, Dependencies: job.Dependencies})
	if err != nil {
		return err
	}

	return os.WriteFile(job.OutputPath, glb, 0644)
}

var reportNoBlender sync.Once

// CheckExisting accepts a .glb which was compiled from the current sources.
// The Blender version and export settings it was compiled with are not
// checked: only a machine with Blender can do anything about those.
func (t *blendTool) CheckExisting(d *Descriptor) error {
	glb, err := os.ReadFile(d.OutputPath)
	if os.IsNotExist(err) {
		return fmt.Errorf("%s has not been compiled yet", d.VFSPath())
	} else if err != nil {
		return err
	}

	stamp, err := readStamp(glb)
	if err != nil {
		return fmt.Errorf("%s: %w", d.VFSPath(), err)
	}

	sourcesHash, err := hashSources(d, stamp.Dependencies)
	if err != nil {
		return err
	}
	if sourcesHash != stamp.Sources {
		return fmt.Errorf("%s is out of date: '%s' or a file it uses has changed since it was compiled", d.VFSPath(), d.Source)
	}

	reportNoBlender.Do(func() {
		_, err := findBlender()
		fmt.Printf("  %v\n  using the existing .glb files where they match their sources\n", err)
	})

	return nil
}

func hashSources(d *Descriptor, dependencies []string) (string, error) {
	hash, err := HashFile(d.SourcePath)
	if err != nil {
		return "", fmt.Errorf("failed to hash source '%s': %w", d.Source, err)
	}

	return withDependencies(hash, d, dependencies), nil
}

// blendStamp is what Forge adds to a .glb, as "forge" in its asset extras.
type blendStamp struct {
	// Sources is the hash of the .blend and its dependencies.
	Sources      string   `json:"sources"`
	Dependencies []string `json:"dependencies"`
}

// A .glb is a 12 byte header (magic, version, total length) followed by
// chunks, each with an 8 byte header (length, type). The first one is the JSON.
const (
	glbMagic      = "glTF"
	glbJSONOffset = 20
)

func splitGLB(glb []byte) (jsonChunk, rest []byte, err error) {
	if len(glb) < glbJSONOffset || string(glb[:4]) != glbMagic {
		return nil, nil, errors.New("not a .glb file")
	}

	end := glbJSONOffset + uint64(binary.LittleEndian.Uint32(glb[12:]))
	if end > uint64(len(glb)) {
		return nil, nil, errors.New("truncated .glb file")
	}

	return glb[glbJSONOffset:end], glb[end:], nil
}

func writeStamp(glb []byte, stamp blendStamp) ([]byte, error) {
	jsonChunk, rest, err := splitGLB(glb)
	if err != nil {
		return nil, err
	}

	// Everything but the asset is kept as raw JSON, so it is not reformatted.
	var document, asset map[string]json.RawMessage
	if err := json.Unmarshal(jsonChunk, &document); err != nil {
		return nil, fmt.Errorf("failed to parse the exported model: %w", err)
	}
	if err := json.Unmarshal(document["asset"], &asset); err != nil {
		return nil, fmt.Errorf("failed to parse the exported model: %w", err)
	}

	if asset["extras"], err = json.Marshal(map[string]blendStamp{"forge": stamp}); err != nil {
		return nil, err
	}
	if document["asset"], err = json.Marshal(asset); err != nil {
		return nil, err
	}
	if jsonChunk, err = json.Marshal(document); err != nil {
		return nil, err
	}

	// Chunks are aligned to 4 bytes, with spaces in the JSON one.
	for len(jsonChunk)%4 != 0 {
		jsonChunk = append(jsonChunk, ' ')
	}

	var stamped bytes.Buffer
	stamped.Write(glb[:glbJSONOffset])
	stamped.Write(jsonChunk)
	stamped.Write(rest)

	result := stamped.Bytes()
	binary.LittleEndian.PutUint32(result[8:], uint32(len(result)))
	binary.LittleEndian.PutUint32(result[12:], uint32(len(jsonChunk)))

	return result, nil
}

func readStamp(glb []byte) (blendStamp, error) {
	var document struct {
		Asset struct {
			Extras struct {
				Forge blendStamp `json:"forge"`
			} `json:"extras"`
		} `json:"asset"`
	}

	jsonChunk, _, err := splitGLB(glb)
	if err != nil {
		return blendStamp{}, err
	}
	if err := json.Unmarshal(jsonChunk, &document); err != nil {
		return blendStamp{}, err
	}
	if document.Asset.Extras.Forge.Sources == "" {
		return blendStamp{}, errors.New("not compiled by Forge")
	}

	return document.Asset.Extras.Forge, nil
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

// findBlender returns the Blender to export with. Every failure wraps
// ErrUnavailable.
var findBlender = sync.OnceValues(func() (blenderInstall, error) {
	install, err := locateBlender()
	if err != nil {
		return install, fmt.Errorf("%w: %w", ErrUnavailable, err)
	}

	return install, nil
})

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
