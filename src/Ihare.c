/* Thin executable wrapper: implementation lives in ibApps. */
extern int _Ihare_main(int argc, char **argv);

int main(int argc, char **argv)
{
    return _Ihare_main(argc, argv);
}
