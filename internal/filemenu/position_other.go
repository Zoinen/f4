//go:build !windows && !darwin

package filemenu

func PointerPoint() Point { return Point{} }

func PanelPoint(x, y, cols, rows int) Point { return Point{} }
