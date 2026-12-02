param([string]$BaseUrl = 'http://127.0.0.1:18080')
$ErrorActionPreference = 'Stop'
$page = Invoke-WebRequest "$BaseUrl/" -UseBasicParsing
if ($page.StatusCode -ne 200 -or $page.Headers['Content-Type'] -notmatch 'text/html' -or $page.Content -notmatch 'Good work starts here') { throw 'Dashboard response failed.' }
$css = Invoke-WebRequest "$BaseUrl/style.css" -UseBasicParsing
if ($css.StatusCode -ne 200 -or $css.Headers['Content-Type'] -notmatch 'text/css') { throw 'Stylesheet response failed.' }
foreach ($path in @('/missing', '/src/main.cpp', '/data/tickets.db')) {
    try { Invoke-WebRequest "$BaseUrl$path" -UseBasicParsing | Out-Null; throw "Unexpected public route: $path" }
    catch { if (-not $_.Exception.Response -or [int]$_.Exception.Response.StatusCode -ne 404) { throw } }
}
'PASS: HTML, CSS, unknown-route handling, and source/data isolation.'

$font = Invoke-WebRequest "$BaseUrl/fonts/Manrope.ttf" -UseBasicParsing
if ($font.StatusCode -ne 200 -or $font.Headers['Content-Type'] -notmatch 'font/ttf' -or $font.RawContentLength -lt 10000) { throw 'Local Manrope font failed.' }
'PASS: Local Manrope font loads.'
