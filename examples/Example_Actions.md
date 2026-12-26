# Example with actions

**Application:** MyApp · **Exe:** `out\build\MyApp.exe`

A list whose items carry actions: the tool triggers them in the application under test when it
runs with `--testing` and has registered the actions. Without a connection everything stays as in
a list without actions — the manual step is always there as text.

- [ ] **V0 Prepare:** Start the application and open the example project.
      `action: open_file path="examples\demo.myproj"`

## A. View

- [ ] **A0 Prepare:** In the View panel load the template, then switch **Edit** on.
      `action: load_template file="presets\view A.tpl"` `action: edit on`
- [ ] **A1 The marker sits at its time:** *Do:* set the marker to 0:20. *See:* the display shows
      0:20, the bar is at one third. `action: set_marker time=0:20`
- [ ] **A2 Like A0, but without editing:** *Do:* reload the template, switch **Edit** off.
      *See:* the handles are gone. `action: @A0` `action: edit off`
- [ ] **A3 By hand:** Make the window narrower at its right edge. The display does not wrap.
