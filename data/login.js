import { BoardApi } from "./api.js";
import { PasswordForm } from "./ui.js";

const form = new PasswordForm(document.getElementById("form"), {
  label: "Sign in",
  busyLabel: "Signing in",
  onSubmit: async (password) => {
    if (!password) {
      form.setError("Enter the password");
      return;
    }

    form.setBusy(true);
    const result = await BoardApi.login(password).catch(() => ({
      error: "Could not reach termlet",
    }));

    if (result.status === 200) {
      location.replace("/");
      return;
    }

    form.setBusy(false);
    if (result.status === 429) {
      form.lockFor(result.wait);
      return;
    }
    form.setError(result.error || "Could not sign in");
  },
});
