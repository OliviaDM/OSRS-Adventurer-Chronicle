[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateNotNullOrEmpty()]
    [string] $PlayerName
)

$encodedPlayer = [System.Uri]::EscapeDataString($PlayerName)
$userAgent = 'OSRS-Adventurer-Chronicle/0.1 (API smoke test)'
$requests = @(
    @{ Name = 'Jagex Hiscores'; Uri = "https://secure.runescape.com/m=hiscore_oldschool/index_lite.json?player=$encodedPlayer" },
    @{ Name = 'Wise Old Man'; Uri = "https://api.wiseoldman.net/v2/players/$encodedPlayer" },
    @{ Name = 'OSRS Wiki prices'; Uri = 'https://prices.runescape.wiki/api/v1/osrs/latest' },
    @{ Name = 'OSRS Wiki mapping'; Uri = 'https://prices.runescape.wiki/api/v1/osrs/mapping' }
)

$failed = $false
foreach ($request in $requests) {
    try {
        $response = Invoke-WebRequest -Uri $request.Uri -Headers @{ 'User-Agent' = $userAgent } -TimeoutSec 20
        $json = $response.Content | ConvertFrom-Json
        if ($null -eq $json) {
            throw 'Response was not valid JSON.'
        }

        [pscustomobject]@{
            Source = $request.Name
            Status = [int] $response.StatusCode
            Bytes = $response.Content.Length
            Result = 'PASS'
        }
    }
    catch {
        $failed = $true
        [pscustomobject]@{
            Source = $request.Name
            Status = 'ERROR'
            Bytes = 0
            Result = $_.Exception.Message
        }
    }
}

if ($failed) {
    exit 1
}
