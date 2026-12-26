# Visual test: <feature>

**Application:** MyApp · **Exe:** `out\build\release\MyApp.exe`

<!--
Template of a Markdown list for Sichttest. Copy it into a folder named under "lists"
in .sichttest/sichttest.project.json and replace the placeholders.

Fixed keywords:
  **Application:**  name the application reports itself with (optional with one application)
  Prepare           an item whose title starts with it is a preparation: no verdict
  `action: …`       an action the tool triggers; the text of the item stays the manual fallback
  `action: @V0`     runs the actions of item V0 at this point

The action names (open_file, load_template, …) belong to your application:
it registers them; the tool knows none of them.
Starting state per item: [ ] open, [x] Pass, [!] Fail, [-] skipped.
-->

- [ ] **V0 Prepare:** Start MyApp and open the demo project.
      `action: open_file path="examples\demo.myproj"`

## A. <First section>

- [ ] **A0 Prepare:** Load template A, then switch **Edit** on.
      `action: load_template file="presets\a.tpl"` `action: edit on`
- [ ] **A1 <What is checked>:** *Do:* <the manual step>. *See:* <what must be visible>.
      `action: <action> <key>=<value>`
- [ ] **A2 Like A0, but without editing:** *Do:* reload the template, switch **Edit** off.
      *See:* the handles are gone. `action: @A0` `action: edit off`
- [ ] **A3 By hand only:** *Do:* make the window narrower at its right edge. *See:* the view
      does not wrap.

## B. <Second section>

- [ ] **B1 <What is checked>:** *Do:* … *See:* …
