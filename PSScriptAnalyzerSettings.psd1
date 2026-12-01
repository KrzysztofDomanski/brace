@{
    # Every default rule runs; Information findings are left out, and any
    # Warning or Error fails the CI job through -EnableExit.
    Severity     = @('Warning', 'Error')

    # install.ps1 runs through `irm | iex`, so its messages must go to the
    # host: Write-Output would put them in the caller's pipeline.
    ExcludeRules = @('PSAvoidUsingWriteHost')
}
