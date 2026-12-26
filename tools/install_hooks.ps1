# =============================================================================
# install_hooks.ps1 - git hooks for the git layer of the retest indicator
# =============================================================================
# Part of the tool Sichttest (docs/Specification.md, section 6.7).
#
# Run it in the repository of the application. Writes .git/hooks/post-commit
# and post-merge; both call weighting_autoupdate.py from THIS folder. Hooks
# belong to one clone - run it once on every machine. Repeatable: its own hooks
# are overwritten (also those up to v0.4.0, which call gewichtung_autoupdate.py),
# others of the same name are not touched, only reported.
$repo = git rev-parse --show-toplevel
if (-not $repo) { Write-Error "not a git repository"; exit 1 }
$hooks = Join-Path $repo ".git/hooks"
$marker = "weighting_autoupdate"
$ours = $marker, "gewichtung_autoupdate"
$script = (Join-Path $PSScriptRoot "weighting_autoupdate.py") -replace '\\', '/'

$postCommit = "#!/bin/sh`n# $marker (install_hooks.ps1)`npython `"$script`" >/dev/null 2>&1 || true`n"
$postMerge  = "#!/bin/sh`n# $marker (install_hooks.ps1)`npython `"$script`" ORIG_HEAD..HEAD >/dev/null 2>&1 || true`n"

foreach ($pair in @(@("post-commit", $postCommit), @("post-merge", $postMerge))) {
    $name = $pair[0]; $content = $pair[1]
    $path = Join-Path $hooks $name
    if ((Test-Path $path) -and -not (Select-String -Path $path -Pattern $ours -SimpleMatch -Quiet)) {
        Write-Warning "$name already exists (not ours) - please merge by hand: $path"
        continue
    }
    [System.IO.File]::WriteAllText($path, $content)
    Write-Host "installed: $name -> $script"
}
