param(
    [string]$Url = 'http://192.168.1.101',
    [Parameter(Mandatory = $true)][string]$Amount,
    [string]$Currency = '₽',
    [string]$Updated = (Get-Date -Format 'HH:mm dd.MM'),
    [int]$Ttl = 3600
)

$body = @{
    ttl = $Ttl
    values = @{
        balance = $Amount
        currency = $Currency
        updated = $Updated
    }
} | ConvertTo-Json -Depth 4 -Compress

$response = Invoke-RestMethod -Method Post -Uri ($Url.TrimEnd('/') + '/api/apps/data') `
    -ContentType 'application/json' -Body $body
$response | ConvertTo-Json -Depth 4
