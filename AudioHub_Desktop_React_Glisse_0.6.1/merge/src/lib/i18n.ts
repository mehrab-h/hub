import { useCallback } from "react";
import { useAppCore } from "../app/AppContext";

/** `t("Open player", "باز کردن پلیر")` — English first, Persian second; one place per string, so the two never drift apart.
 * A missing Persian text falls back to the English one (right for names like Bluetooth or AHPC). */
export type Translate = (en: string, fa?: string) => string;
export const translator = (language: string): Translate => (en, fa) => (language === "fa" && fa !== undefined ? fa : en);
export function useT(): Translate {
  const { settings } = useAppCore();
  const language = settings.language;
  return useCallback(translator(language), [language]);
}
