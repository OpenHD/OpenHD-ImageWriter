package main

import (
	"fmt"
	"os"
	"strconv"

	ext4 "github.com/go-filesystems/ext4"
	fat32 "github.com/go-filesystems/fat32"
	filesystem "github.com/go-filesystems/interface"
)

func main() {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func run(args []string) error {
	if len(args) != 3 {
		return fmt.Errorf("expected filesystem type, image, and size in bytes")
	}
	size, err := strconv.ParseInt(args[2], 10, 64)
	if err != nil || size <= 0 {
		return fmt.Errorf("invalid filesystem size")
	}
	info, err := os.Stat(args[1])
	if err != nil {
		return err
	}
	if !info.Mode().IsRegular() {
		return fmt.Errorf("expected a regular partition image file")
	}
	var fs filesystem.Filesystem
	switch args[0] {
	case "ext4":
		if size < info.Size() {
			return fmt.Errorf("shrinking the system filesystem is unavailable")
		}
		fs, err = ext4.Open(args[1], -1)
	case "fat32":
		fs, err = fat32.Open(args[1], -1)
	default:
		return fmt.Errorf("unsupported filesystem type")
	}
	if err != nil {
		return err
	}
	resizer, ok := fs.(filesystem.Resizer)
	if !ok {
		fs.Close()
		return fmt.Errorf("filesystem has no resize support")
	}
	err = resizer.Resize(size)
	closeErr := fs.Close()
	if err != nil {
		return err
	}
	return closeErr
}
