param([string]$Directory)
$ErrorActionPreference = 'Stop'
$rsa = [System.Security.Cryptography.RSA]::Create(2048)
try {
    $request = [System.Security.Cryptography.X509Certificates.CertificateRequest]::new(
        'CN=fixture.local', $rsa, [System.Security.Cryptography.HashAlgorithmName]::SHA256,
        [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
    $names = [System.Security.Cryptography.X509Certificates.SubjectAlternativeNameBuilder]::new()
    $names.AddDnsName('fixture.local')
    $names.AddIpAddress([Net.IPAddress]::Parse('2001:db8::10'))
    $request.CertificateExtensions.Add($names.Build())
    $start = [DateTimeOffset]::UtcNow.AddHours(-1)
    $cert = $request.CreateSelfSigned($start, $start.AddDays(2))
    [IO.File]::WriteAllText((Join-Path $Directory 'fixture.key'), $rsa.ExportPkcs8PrivateKeyPem())
    [IO.File]::WriteAllText((Join-Path $Directory 'fixture.pem'), $cert.ExportCertificatePem())
    $cert.Dispose()
    $expired = $request.CreateSelfSigned($start.AddDays(-5), $start.AddDays(-1))
    [IO.File]::WriteAllText((Join-Path $Directory 'expired.pem'), $expired.ExportCertificatePem())
    $expired.Dispose()
    $foreignKey = [System.Security.Cryptography.RSA]::Create(2048)
    try {
        $foreignRequest = [System.Security.Cryptography.X509Certificates.CertificateRequest]::new(
            'CN=fixture.local', $foreignKey, [System.Security.Cryptography.HashAlgorithmName]::SHA256,
            [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
        $foreignRequest.CertificateExtensions.Add($names.Build())
        $foreign = $foreignRequest.CreateSelfSigned($start, $start.AddDays(2))
        [IO.File]::WriteAllText((Join-Path $Directory 'foreign.pem'), $foreign.ExportCertificatePem())
        [IO.File]::WriteAllText((Join-Path $Directory 'foreign.key'), $foreignKey.ExportPkcs8PrivateKeyPem())
        $foreign.Dispose()
    } finally {
        $foreignKey.Dispose()
    }
} finally {
    $rsa.Dispose()
}

