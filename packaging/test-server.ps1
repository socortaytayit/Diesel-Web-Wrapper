# Stands in for the Diesel server while the release workflow tries the installer.
$web = [Net.HttpListener]::new()
$web.Prefixes.Add('http://localhost:8099/')
$web.Start()
while ($true) {
  $c = $web.GetContext()
  $c.Response.ContentType = 'text/html'
  $c.Response.Close([Text.Encoding]::UTF8.GetBytes('<title>Test page</title>ok'), $false)
}
