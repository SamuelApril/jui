/* A sign-up form: fields, a password, a dropdown, a checkbox, validation. */
#include <jui.h>
#include <string.h>

int main(void)
{
    char name[64] = "", email[128] = "", password[64] = "";
    const char *roles[] = {"Developer", "Designer", "Writer", "Other"};
    uint32_t role = JUI_NO_SELECTION;
    bool newsletter = true;
    char welcome[160] = "";

    while (jui_window("Sign up")) {
        jui_title("Create an account");
        jui_input("Name", name);
        jui_input("Email", email);
        jui_password("Password (8 or more characters)", password);
        jui_choice("Role", roles, &role);
        jui_checkbox("Send me the newsletter", &newsletter);

        bool ready = name[0] && strchr(email, '@') && strlen(password) >= 8 && role != JUI_NO_SELECTION;

        jui_row("actions") {
            if (jui_button("Clear")) {
                name[0] = email[0] = password[0] = welcome[0] = 0;
                role = JUI_NO_SELECTION;
            }
            if (jui_button("Sign up", ready ? "primary" : "primary disabled")) {
                strcpy(welcome, jui_format("Welcome, %s!", name));
                memset(password, 0, sizeof password);
            }
        }
        if (welcome[0]) jui_text(welcome, "success");
    }
    return 0;
}
