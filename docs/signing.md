# Releases

A tag that starts with `v` makes `.github/workflows/release.yml` build the Windows app,
sign it with Azure Artifact Signing, upload the signed setup program to VirusTotal and
publish it as a release, together with the Linux downloads. Nothing else is signed: not
`main`, and not a run started by hand from the Actions page, which only builds and checks.

Everything in the setup program that Windows loads is signed: the app, the modem, Pat, the
Qt libraries and the uninstaller. Then the setup program itself is signed.

No Azure password or key is stored in GitHub. Azure trusts this repository's `signing`
environment directly.

## Make a release

1. Update the version in the `project(...)` line of `desktop/CMakeLists.txt`.
   If you want to introduce the release, write the introduction in
   `docs/releases/VERSION.md` (for example, `docs/releases/0.5.0.md`).
   It belongs above the downloads in the release notes. Commit both changes together.
2. Tag the commit with the version number and push the tag. For 0.2.0, run
   `git tag v0.2.0 && git push origin v0.2.0`.
   You can also create the tag when you make a release on GitHub.
   The workflow adds the Windows installer and Linux downloads about 6 minutes
   after you push or create the tag, or about 16 minutes if it has to build Qt first.
   It also writes the release notes and replaces any notes you entered on GitHub.

To try the process without making a finished release, add a suffix, such as `v0.2.0-rc.1`.
It is signed and scanned the same way, and published as a prerelease. The app then calls itself
0.2.0-rc.1, and it tells the people who have it when 0.2.0 is out.

After a finished release, raise the version in `desktop/CMakeLists.txt` on `dev` right away.
Otherwise new development builds still count as older than that release, and offer it as an update.

Building Qt for Windows accounts for the extra 10 minutes. GitHub caches the
build for later runs and removes it after a week without use.

If a job fails for a reason outside the code, use **Re-run failed jobs**. The jobs that
passed are not run again.

## Set it up once

### 1. Azure

This uses the sign-in that already signs
[wsjtx-remote](https://github.com/ckoval7/wsjtx-remote/blob/main/docs/signing.md). Open
[Azure Cloud Shell](https://shell.azure.com), choose Bash, and paste:

```bash
(
set -e
APP=$(az ad app list --display-name "wsjtx-remote signing" --query "[0].appId" -o tsv)
[ -n "$APP" ] || { echo "There is no app called wsjtx-remote signing. See its docs/signing.md"; exit 1; }
az ad app federated-credential create --id "$APP" --parameters '{
  "name": "post73-signing",
  "issuer": "https://token.actions.githubusercontent.com",
  "subject": "repo:ckoval7@7625615/post73@1513335117:environment:signing",
  "audiences": ["api://AzureADTokenExchange"]
}' -o none
echo "Azure now trusts post73."
)
```

The numbers in `subject` are GitHub's permanent ids for the owner and this repository.

### 2. GitHub

In [Settings > Environments](https://github.com/ckoval7/post73/settings/environments):

1. Make an environment called `signing`.
2. Under **Deployment branches and tags**, choose **Selected branches and tags** and add only
   the tag `v*`. Then GitHub itself refuses to sign anything else.
3. Add an environment secret `VT_API_KEY` with the API key from your
   [VirusTotal account](https://www.virustotal.com/gui/my-apikey).
4. Add these **environment variables**, with the same values as in wsjtx-remote's
   [`signing` environment](https://github.com/ckoval7/wsjtx-remote/settings/environments):
   `AZURE_CLIENT_ID`, `AZURE_TENANT_ID`, `AZURE_SUBSCRIPTION_ID`, `SIGNING_ENDPOINT`,
   `SIGNING_ACCOUNT`, `SIGNING_PROFILE`. None of them is secret.

GitHub offers environment settings for a private repository only on a paid plan, such as Pro.
On the free plan, either make the repository public first, or add the same names under
[Settings > Secrets and variables > Actions](https://github.com/ckoval7/post73/settings/secrets/actions).
In the second case only the workflow file limits signing to tags.

## If it fails

- **Azure login fails with "No matching federated identity record"**: compare the subject in
  the log with the one in step 1. They must be the same, character for character.
- **Signing fails with 403**: the endpoint is for another region than the account, or the
  account or profile name is wrong.
- **"The tag is ..., but desktop/CMakeLists.txt says ..."**: change one to match, and tag again.
