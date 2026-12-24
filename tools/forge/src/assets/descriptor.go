package assets

import (
	"bytes"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

// DescriptorSuffix identifies an asset descriptor. Plain ".json" is not used
// because a source asset may itself be a JSON file, and the two must remain
// distinguishable.
const DescriptorSuffix = ".asset.json"

// EngineDir is the directory Pandora's own assets are written to, inside the
// top level directory of data/core they belong in: an engine shader is loaded
// as /shaders/pandora/x.wgsl. Those paths are reserved for the engine, so a
// project can neither override an engine asset nor add its own beside them.
const EngineDir = "pandora"

// Root is a directory of descriptors and the sources they name.
type Root struct {
	Dir string
	// Engine marks Pandora's own assets, the only ones which may be written to
	// the engine's reserved paths.
	Engine bool
}

// commonFields are the descriptor keys handled by the compiler itself. Every
// other key is passed through to the tool as its options.
var commonFields = map[string]bool{
	"source":      true,
	"destination": true,
	"tool":        true,
}

// Descriptor is a parsed asset descriptor, for a single file. One whose source
// is a directory becomes a Descriptor for each file in it.
type Descriptor struct {
	// DescriptorPath is the absolute path of the descriptor file.
	DescriptorPath string
	// RelPath is the descriptor's path relative to the project root, used in
	// messages and stored in the cache index. When the source is a directory,
	// the file's path in it follows in brackets.
	RelPath string
	// Engine is set for descriptors from Pandora's own assets directory.
	Engine bool

	// Source is the input file, relative to its assets directory.
	Source string
	// Destination is the output file, relative to the data/core directory.
	Destination string
	// Tool optionally overrides extension-based tool selection.
	Tool string

	// SourcePath and OutputPath are the resolved absolute paths.
	SourcePath string
	OutputPath string

	// Options holds the tool-specific fields as canonical JSON. Keys are
	// sorted by encoding/json, so the encoding is stable enough to hash.
	Options []byte
}

// VFSPath returns the destination as the game sees it through the VFS, which
// is also the key used by the manifest and the cache index.
func (d *Descriptor) VFSPath() string {
	return "/" + filepath.ToSlash(d.Destination)
}

// DecodeOptions unmarshals the tool-specific fields into out, rejecting any
// field the tool does not recognise. A typo'd option should fail the build
// rather than silently ship a wrongly compiled asset.
//
// Errors are returned without the descriptor's path, as the compiler adds it
// when it reports the failure.
func (d *Descriptor) DecodeOptions(out any) error {
	decoder := json.NewDecoder(bytes.NewReader(d.Options))
	decoder.DisallowUnknownFields()
	if err := decoder.Decode(out); err != nil {
		return err
	}

	return nil
}

// Discover walks every root and parses the descriptors it finds, skipping roots
// that do not exist. Results are sorted by descriptor path so that runs are
// reproducible.
func Discover(projectRoot string, roots []Root, dataCoreDir string) ([]*Descriptor, error) {
	var descriptors []*Descriptor

	for _, root := range roots {
		if _, err := os.Stat(root.Dir); os.IsNotExist(err) {
			continue
		}

		err := filepath.Walk(root.Dir, func(path string, info os.FileInfo, err error) error {
			if err != nil {
				return err
			}

			if info.IsDir() || !strings.HasSuffix(info.Name(), DescriptorSuffix) {
				return nil
			}

			descriptor, err := parseDescriptor(path, projectRoot, root)
			if err != nil {
				return err
			}

			files, err := expand(descriptor, root.Dir)
			if err != nil {
				return err
			}

			for _, file := range files {
				if err := resolve(file, dataCoreDir); err != nil {
					return err
				}
			}

			descriptors = append(descriptors, files...)
			return nil
		})

		if err != nil {
			return nil, err
		}
	}

	sort.Slice(descriptors, func(i, j int) bool {
		return descriptors[i].RelPath < descriptors[j].RelPath
	})

	if err := checkForDuplicates(descriptors); err != nil {
		return nil, err
	}

	return descriptors, nil
}

func parseDescriptor(path, projectRoot string, root Root) (*Descriptor, error) {
	relPath, err := filepath.Rel(projectRoot, path)
	if err != nil {
		return nil, fmt.Errorf("failed to get relative path for %s: %w", path, err)
	}
	relPath = filepath.ToSlash(relPath)

	data, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("failed to read %s: %w", relPath, err)
	}

	// Decode twice: once for the fields the compiler owns, and once as a raw
	// map so the remaining fields can be handed to the tool.
	var fields map[string]json.RawMessage
	if err := json.Unmarshal(data, &fields); err != nil {
		return nil, fmt.Errorf("failed to parse %s: %w", relPath, err)
	}

	descriptor := &Descriptor{
		DescriptorPath: path,
		RelPath:        relPath,
		Engine:         root.Engine,
	}

	var common struct {
		Source      string `json:"source"`
		Destination string `json:"destination"`
		Tool        string `json:"tool"`
	}
	if err := json.Unmarshal(data, &common); err != nil {
		return nil, fmt.Errorf("failed to parse %s: %w", relPath, err)
	}

	descriptor.Source = common.Source
	descriptor.Destination = common.Destination
	descriptor.Tool = common.Tool

	options := make(map[string]json.RawMessage, len(fields))
	for key, value := range fields {
		if !commonFields[key] {
			options[key] = value
		}
	}

	// json.Marshal sorts map keys, giving a canonical encoding to hash.
	descriptor.Options, err = json.Marshal(options)
	if err != nil {
		return nil, fmt.Errorf("failed to encode options of %s: %w", relPath, err)
	}

	return descriptor, nil
}

// expand finds the descriptor's source. If it is a directory, it returns a
// descriptor for every file in it, as if each had its own with the same fields.
// Other descriptors are skipped, and so are hidden files, which editors and
// operating systems leave behind.
func expand(d *Descriptor, assetsDir string) ([]*Descriptor, error) {
	if d.Source == "" {
		return nil, fmt.Errorf("%s: 'source' is required", d.RelPath)
	}

	if err := validateRelative(d.RelPath, "source", d.Source); err != nil {
		return nil, err
	}

	d.Source = filepath.ToSlash(filepath.Clean(d.Source))
	d.SourcePath = filepath.Join(assetsDir, filepath.FromSlash(d.Source))

	info, err := os.Stat(d.SourcePath)
	if err != nil {
		return nil, fmt.Errorf("%s: source '%s' cannot be read: %w", d.RelPath, d.Source, err)
	}
	if !info.IsDir() {
		return []*Descriptor{d}, nil
	}

	var files []*Descriptor
	err = filepath.WalkDir(d.SourcePath, func(path string, entry os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if path != d.SourcePath && strings.HasPrefix(entry.Name(), ".") {
			if entry.IsDir() {
				return filepath.SkipDir
			}
			return nil
		}
		if entry.IsDir() || strings.HasSuffix(entry.Name(), DescriptorSuffix) {
			return nil
		}

		name, err := filepath.Rel(d.SourcePath, path)
		if err != nil {
			return err
		}
		name = filepath.ToSlash(name)

		file := *d
		file.RelPath = fmt.Sprintf("%s (%s)", d.RelPath, name)
		file.Source = d.Source + "/" + name
		file.SourcePath = path
		if d.Destination != "" {
			tool, err := ToolFor(&file)
			if err != nil {
				return err
			}
			file.Destination = d.Destination + "/" + withOutputExtension(name, tool)
		}
		files = append(files, &file)
		return nil
	})
	if err != nil {
		return nil, fmt.Errorf("%s: source '%s' cannot be read: %w", d.RelPath, d.Source, err)
	}

	return files, nil
}

// withOutputExtension returns the path with the extension of the tool's output.
func withOutputExtension(path string, tool Tool) string {
	extension := filepath.Ext(path)
	return strings.TrimSuffix(path, extension) + tool.OutputExtension(extension)
}

// resolve works out where the output of a single file goes.
func resolve(d *Descriptor, dataCoreDir string) error {
	tool, err := ToolFor(d)
	if err != nil {
		return err
	}

	if d.Destination == "" {
		d.Destination = withOutputExtension(d.Source, tool)
	} else if err := validateRelative(d.RelPath, "destination", d.Destination); err != nil {
		return err
	}

	d.Destination = filepath.ToSlash(filepath.Clean(d.Destination))

	if d.Engine && !IsEnginePath(d.Destination) {
		return fmt.Errorf("%s: engine assets must be written to '<directory>/%s/', got '%s'", d.RelPath, EngineDir, d.Destination)
	}
	if !d.Engine && IsEnginePath(d.Destination) {
		return fmt.Errorf("%s: '%s' is reserved for Pandora's own assets", d.RelPath, d.Destination)
	}
	d.OutputPath = filepath.Join(dataCoreDir, filepath.FromSlash(d.Destination))

	return nil
}

// IsEnginePath reports whether a destination, relative to data/core, is one of
// the paths reserved for Pandora's own assets.
func IsEnginePath(destination string) bool {
	parts := strings.SplitN(filepath.ToSlash(destination), "/", 3)
	return len(parts) == 3 && parts[1] == EngineDir
}

// validateRelative rejects paths that would let a descriptor read or write
// outside of the directory it is confined to.
func validateRelative(descriptorPath, field, value string) error {
	if filepath.IsAbs(value) || strings.HasPrefix(value, "/") {
		return fmt.Errorf("%s: '%s' must be a relative path, got '%s'", descriptorPath, field, value)
	}

	cleaned := filepath.ToSlash(filepath.Clean(value))
	if cleaned == ".." || strings.HasPrefix(cleaned, "../") {
		return fmt.Errorf("%s: '%s' must not escape its root, got '%s'", descriptorPath, field, value)
	}

	return nil
}

// checkForDuplicates rejects two descriptors writing to the same destination,
// which would otherwise be a race whose winner depends on scheduling.
func checkForDuplicates(descriptors []*Descriptor) error {
	seen := make(map[string]string, len(descriptors))
	for _, descriptor := range descriptors {
		destination := descriptor.VFSPath()
		if previous, exists := seen[destination]; exists {
			return fmt.Errorf("%s and %s both write to '%s'", previous, descriptor.RelPath, destination)
		}
		seen[destination] = descriptor.RelPath
	}

	return nil
}
